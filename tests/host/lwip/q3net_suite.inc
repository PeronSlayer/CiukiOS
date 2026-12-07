/* fx-q3net: Quake III's Winsock call order against the production facade and
 * native stack. Peers below are deterministic wire fixtures, never Internet
 * connections or substitutes for the unmodified game's protocol engine. */
extern int ws_gethostname(char *,int);
static _Atomic bool q3net_active;
static _Atomic unsigned q3net_queries,q3net_broadcasts,q3net_challenges,q3net_connects;
static _Atomic unsigned q3net_motds,q3net_game_packets;
static unsigned q3net_list(unsigned char *out,unsigned count,unsigned first,bool end)
{
    memset(out,0xff,4);memcpy(out+4,"getserversResponse",18);unsigned at=22;
    for(unsigned i=0;i<count;i++) {
        out[at++]='\\';put32(out+at,0xcb007109);at+=4;
        put16(out+at,27960+first+i);at+=2;
    }
    memcpy(out+at,end?"\\EOT":"\\",end?4:1);return at+(end?4:1);
}
static bool q3net_wire(const unsigned char *f,const unsigned char *body,unsigned size,unsigned port)
{
    if(!q3net_active || (port!=27950 && port!=27951 && port!=27960))return false;
    if(port==27960 && size==1400) {
        q3net_game_packets++;
        udp_reply_from(f,port,get16(f+34),body,size,false,0xcb007109);return true;
    }
    CHECK(size>=4 && !memcmp(body,"\xff\xff\xff\xff",4));
    unsigned char response[1472];unsigned n=0;uint32_t source=0xcb007109;
    if(port==27950) {
        CHECK(!memcmp(f+30,"\xcb\x00\x71\x09",4));
        CHECK((size==17 && (!memcmp(body+4,"getservers 68",13) || !memcmp(body+4,"getservers 43",13))) ||
              (size==28 && !memcmp(body+4,"getservers 66 empty full",24)));
        q3net_queries++;
        /* More than 1 KiB, then a second datagram: 256 binary entries in all.
         * Each datagram fits Ethernet MTU. */
        n=q3net_list(response,206,0,false);
        udp_reply_from(f,port,get16(f+34),response,n,false,source);
        n=q3net_list(response,50,206,true);
    } else if(port==27951) {
        CHECK(size>12 && !memcmp(body+4,"getmotd ",8));q3net_motds++;
        static const char motd[]="\xff\xff\xff\xffmotd \"\\challenge\\42\\motd\\fixture\"";
        memcpy(response,motd,sizeof(motd)-1);n=sizeof(motd)-1;
    } else if(size==15 && !memcmp(body+4,"getinfo xxx",11)) {
        if(!memcmp(f+30,"\xff\xff\xff\xff",4))q3net_broadcasts++;
        static const char info[]="\xff\xff\xff\xffinfoResponse\n\\protocol\\68\\hostname\\fixture";
        memcpy(response,info,sizeof(info)-1);n=sizeof(info)-1;
    } else if(size==16 && !memcmp(body+4,"getchallenge",12)) {
        q3net_challenges++;
        static const char challenge[]="\xff\xff\xff\xff" "challengeResponse 42";
        memcpy(response,challenge,sizeof(challenge)-1);n=sizeof(challenge)-1;
    } else {
        /* NET_OutOfBandData leaves 'connect ' before the compressed body.
         * Treat that body as opaque: this fixture tests byte transport only. */
        CHECK(size==128 && !memcmp(body+4,"connect ",8));q3net_connects++;
        static const char connected[]="\xff\xff\xff\xff" "connectResponse";
        memcpy(response,connected,sizeof(connected)-1);n=sizeof(connected)-1;
    }
    udp_reply_from(f,port,get16(f+34),response,n,false,source);return true;
}
static uintptr_t q3net_open(int family,unsigned port,unsigned padding)
{
    uintptr_t s=ws_socket(family,SOCK_DGRAM,family==AF_IPX?NSPROTO_IPX:IPPROTO_UDP);
    CHECK(s!=UINTPTR_MAX);uint32_t nonblock=1;int broadcast=1;
    CHECK(!ioctlsocket(s,(int)0x8004667eU,&nonblock));
    CHECK(!ws_setsockopt(s,0xffff,0x20,(char *)&broadcast,4));
    unsigned char address_[16];memset(address_,padding,sizeof(address_));
    if(family==AF_INET) {
        struct ciuki_sockaddr_in a;memset(&a,padding,sizeof(a));
        a.family=AF_INET;a.port=PP_HTONS(port);a.address=0;
        memcpy(address_,&a,16);
    } else {
        memset(address_,0,14);address_[0]=AF_IPX;put16(address_+12,port);
    }
    unsigned char saved[16];memcpy(saved,address_,16);
    int r=ws_bind(s,address_,family==AF_IPX?14:16);
    CHECK(!memcmp(saved,address_,16));
    if(r) {
        if(WSAGetLastError()!=10048)fprintf(stderr,"unexpected bind error=%d family=%d port=%u\n",WSAGetLastError(),family,port);
        CHECK(WSAGetLastError()==10048);CHECK(!closesocket(s));return 0;
    }
    return s;
}
static int q3net_receive(uintptr_t s,char *data,unsigned bytes,struct ciuki_sockaddr_in *from)
{
    struct facade_set set={.count=1,.socket={s}};
    struct { int32_t seconds,microseconds; } timeout={1,0};
    CHECK(ws_select(0,&set,0,0,&timeout)==1);
    int n=16,r=ws_recvfrom(s,data,(int)bytes,0,from,&n);
    CHECK(r>=0 && n==16 && from->family==AF_INET);
    for(unsigned i=0;i<8;i++)CHECK(!from->zero[i]);
    return r;
}
static void q3net_addresses(void)
{
    /* A distinct padding pattern in every one of the ten retry ports; an IPX
     * socket beside the IPv4 sockets must not change their family metadata. */
    uintptr_t ip[10];for(unsigned i=0;i<10;i++) { ip[i]=q3net_open(AF_INET,27960+i,0xa0+i);CHECK(ip[i]); }
    uintptr_t ipx=q3net_open(AF_IPX,27960,0xe5);CHECK(ipx);
    for(unsigned i=0;i<10;i++)CHECK(!q3net_open(AF_INET,27960+i,0x70+i));
    for(unsigned i=0;i<10;i++) {
        struct ciuki_sockaddr_in a;int n=16;
        CHECK(!ws_getsockname(ip[i],&a,&n) && n==16 && a.family==AF_INET && a.port==PP_HTONS(27960+i));
        CHECK(!closesocket(ip[i]));
    }
    unsigned char a[16];memset(a,0x96,16);int n=16;
    CHECK(!ws_getsockname(ipx,a,&n) && n==14 && a[0]==AF_IPX && a[14]==0x96 && a[15]==0x96);
    /* IPv4 reuses a table slot while the IPX handle remains alive. */
    uintptr_t s=q3net_open(AF_INET,27960,0xff);CHECK(s);
    CHECK(!closesocket(s) && !closesocket(ipx));drain();
    puts("PASS fx-q3net NET_IPSocket: ten poisoned-padding binds, FIONBIO, SO_BROADCAST, genuine port conflicts, IPX coexistence and slot reuse");
}
static void q3net_invalid_addresses(void)
{
    uintptr_t s=ws_socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);CHECK(s!=UINTPTR_MAX);
    struct { struct ciuki_sockaddr_in address;unsigned char extra[8]; } a;
    memset(&a,0xcd,sizeof(a));a.address.family=AF_INET;a.address.port=0;a.address.address=0;
    CHECK(ws_bind(s,&a,15)==-1 && WSAGetLastError()==10014);
    CHECK(ws_connect(s,&a,15)==-1 && WSAGetLastError()==10014);
    CHECK(ws_sendto(s,"a",1,0,&a,15)==-1 && WSAGetLastError()==10014);
    CHECK(ws_bind(s,NULL,16)==-1 && WSAGetLastError()==10014);
    CHECK(!ws_bind(s,&a,sizeof(a)));
    /* Caller padding and a larger address buffer are ignored on connect and
     * sendto too; the same native reserved-byte rule must never leak there. */
    uintptr_t peer=q3net_open(AF_INET,27970,0xb7);CHECK(peer);
    a.address.address=PP_HTONL(0x7f000001);a.address.port=PP_HTONS(27970);
    CHECK(!ws_connect(s,&a,sizeof(a)) && ws_send(s,"connected",9,0)==9);
    char data[16];struct ciuki_sockaddr_in from;
    CHECK(q3net_receive(peer,data,sizeof(data),&from)==9 && !memcmp(data,"connected",9));
    CHECK(ws_sendto(s,"addressed",9,0,&a,sizeof(a))==9);
    CHECK(q3net_receive(peer,data,sizeof(data),&from)==9 && !memcmp(data,"addressed",9));
    for(unsigned i=0;i<8;i++)CHECK(a.address.zero[i]==0xcd && a.extra[i]==0xcd);
    CHECK(!closesocket(peer) && !closesocket(s));drain();
    puts("PASS fx-q3net bind/connect/sendto length validation, larger buffers, ignored input padding");
}
static void q3net_discovery(void)
{
    uintptr_t occupied=q3net_open(AF_INET,27960,0);CHECK(occupied);
    uintptr_t s=0;unsigned port;
    for(port=27960;port<27970;port++)if((s=q3net_open(AF_INET,port,0xd4)))break;
    CHECK(s && port==27961);
    uintptr_t ipx=q3net_open(AF_IPX,27961,0xe9);CHECK(ipx);
    char hostname[256];CHECK(!ws_gethostname(hostname,sizeof(hostname)));
    struct facade_host *h=ws_gethostbyname(hostname);
    CHECK(h && h->family==AF_INET && h->length==4 && h->addresses[0] && !h->addresses[1]);
    uint32_t own;memcpy(&own,h->addresses[0],4);CHECK(own==PP_HTONL(0xc0000264));
    h=ws_gethostbyname("update.quake3arena.com");CHECK(h && h->family==AF_INET && h->length==4);
    struct ciuki_sockaddr_in update={.family=AF_INET,.port=PP_HTONS(27951)};
    memcpy(&update.address,h->addresses[0],4);q3net_active=true;
    static const char motd[]="\xff\xff\xff\xffgetmotd \"\\challenge\\42\\renderer\\fixture\\version\\fixture\"\n";
    CHECK(ws_sendto(s,motd,sizeof(motd)-1,0,&update,16)==sizeof(motd)-1);
    char data[16384];struct ciuki_sockaddr_in from;int n=16;
    CHECK(q3net_receive(s,data,sizeof(data),&from)>8 && !memcmp(data+4,"motd ",5) && from.port==update.port);
    h=ws_gethostbyname("master.quake3arena.com");CHECK(h && h->family==AF_INET && h->length==4);
    struct ciuki_sockaddr_in to;memset(&to,0xab,sizeof(to));
    to.family=AF_INET;to.port=PP_HTONS(27950);memcpy(&to.address,h->addresses[0],4);
    CHECK(to.address==PP_HTONL(0xcb007109));q3net_active=true;
    CHECK(ws_recvfrom(s,data,sizeof(data),0,&from,&n)==-1 && WSAGetLastError()==10035);
    static const char *queries[]={"\xff\xff\xff\xffgetservers 68","\xff\xff\xff\xffgetservers 66 empty full","\xff\xff\xff\xffgetservers 43"};
    for(unsigned query=0;query<3;query++) {
        unsigned length=(unsigned)strlen(queries[query]);
        CHECK(ws_sendto(s,queries[query],(int)length,0,&to,16)==(int)length);
        unsigned entries=0;
        for(unsigned part=0;part<2;part++) {
            unsigned char expected[1472];unsigned count=part?50:206;
            unsigned bytes=q3net_list(expected,count,entries,part!=0);
            CHECK(q3net_receive(s,data,sizeof(data),&from)==(int)bytes && !memcmp(data,expected,bytes));
            CHECK(from.address==to.address && from.port==to.port);entries+=count;
        }
        CHECK(entries==256);
    }
    to.port=PP_HTONS(27960);
    static const char challenge[]="\xff\xff\xff\xffgetchallenge";
    CHECK(ws_sendto(s,challenge,sizeof(challenge)-1,0,&to,16)==sizeof(challenge)-1);
    CHECK(q3net_receive(s,data,sizeof(data),&from)==24 && !memcmp(data+4,"challengeResponse 42",20));
    char connect_data[128];for(unsigned i=0;i<sizeof(connect_data);i++)connect_data[i]=(char)i;
    memset(connect_data,0xff,4);memcpy(connect_data+4,"connect ",8);
    CHECK(ws_sendto(s,connect_data,sizeof(connect_data),0,&to,16)==sizeof(connect_data));
    CHECK(q3net_receive(s,data,sizeof(data),&from)==19 && !memcmp(data+4,"connectResponse",15));
    char fragment[1400];for(unsigned i=0;i<sizeof(fragment);i++)fragment[i]=(char)i;
    CHECK(ws_sendto(s,fragment,sizeof(fragment),0,&to,16)==sizeof(fragment));
    CHECK(q3net_receive(s,data,sizeof(data),&from)==sizeof(fragment) && !memcmp(data,fragment,sizeof(fragment)));
    to.address=UINT32_MAX;
    static const char info[]="\xff\xff\xff\xffgetinfo xxx";
    int disabled=0;CHECK(!ws_setsockopt(s,0xffff,0x20,(char *)&disabled,4));
    CHECK(ws_sendto(s,info,sizeof(info)-1,0,&to,16)==-1 && WSAGetLastError()==10013);
    disabled=1;CHECK(!ws_setsockopt(s,0xffff,0x20,(char *)&disabled,4));
    CHECK(ws_sendto(s,info,sizeof(info)-1,0,&to,16)==sizeof(info)-1);
    CHECK(q3net_receive(s,data,sizeof(data),&from)>16 && !memcmp(data+4,"infoResponse",12));
    CHECK(q3net_queries==3 && q3net_challenges==1 && q3net_connects==1 && q3net_broadcasts==1 && q3net_motds==1 && q3net_game_packets==1);
    n=16;CHECK(ws_recvfrom(s,data,sizeof(data),0,&from,&n)==-1 && WSAGetLastError()==10035);
    q3net_active=false;CHECK(!closesocket(ipx) && !closesocket(s) && !closesocket(occupied));drain();
    puts("PASS fx-q3net hostname/local address, MOTD/master DNS, getservers protocols 43/66/68, 256 binary entries in two datagrams, challenge/connect and 1400-byte game transport, LAN broadcast, nonblocking drain");
}
/* fx-q3fps30: NET_GetPacket's poll of an idle game. Quake III calls recvfrom
 * on its IP and IPX sockets from every Sys_GetEvent, several times a frame
 * (trial package upd13f: 227-312 calls a second, 211 us each). An empty
 * nonblocking datagram socket answers in the caller; data, a truncating
 * buffer, a peek, a blocking receive and a shut socket still take the
 * worker's path with unchanged results. */
static void q3net_frame_poll(void)
{
    extern void net_socket_receive_stats(uint64_t *,uint64_t *);
    uintptr_t s=q3net_open(AF_INET,27960,0),ipx=q3net_open(AF_IPX,27960,0),peer=q3net_open(AF_INET,27971,0);
    CHECK(s && ipx && peer);
    char data[16384];struct ciuki_sockaddr_in from;unsigned char ipx_from[16];int n;
    uint64_t empty0,worker0,empty,worker;net_socket_receive_stats(&empty0,&worker0);
    for(unsigned frame=0;frame<64;frame++)for(unsigned poll=0;poll<3;poll++) {
        n=16;memset(&from,0x5a,sizeof(from));
        CHECK(ws_recvfrom(s,data,sizeof(data),0,&from,&n)==-1 && WSAGetLastError()==10035 && n==16);
        n=14;CHECK(ws_recvfrom(ipx,data,sizeof(data),0,ipx_from,&n)==-1 && WSAGetLastError()==10035);
    }
    net_socket_receive_stats(&empty,&worker);
    printf("COST fx-q3fps30 empty recvfrom: 64 frames, 3 polls of 2 sockets each: %llu answered by the caller, %llu handed to the socket worker (before: 384)\n",
           (unsigned long long)(empty-empty0),(unsigned long long)(worker-worker0));
    CHECK(empty-empty0==384 && worker==worker0);
    /* A datagram that arrives is received on the very next poll, whole, with its sender. */
    struct ciuki_sockaddr_in to={.family=AF_INET,.port=PP_HTONS(27960),.address=PP_HTONL(0x7f000001)};
    CHECK(ws_sendto(peer,"snapshot",8,0,&to,16)==8);
    CHECK(q3net_receive(s,data,sizeof(data),&from)==8 && !memcmp(data,"snapshot",8) && from.port==PP_HTONS(27971));
    net_socket_receive_stats(&empty0,&worker0);CHECK(worker0==worker+1);
    n=16;CHECK(ws_recvfrom(s,data,sizeof(data),0,&from,&n)==-1 && WSAGetLastError()==10035);
    /* A peek and a short buffer keep the worker's results (WSAEMSGSIZE). */
    CHECK(ws_sendto(peer,"snapshot",8,0,&to,16)==8);
    struct facade_set set={.count=1,.socket={s}};struct { int32_t seconds,microseconds; } timeout={1,0};
    CHECK(ws_select(0,&set,0,0,&timeout)==1);
    n=16;CHECK(ws_recvfrom(s,data,sizeof(data),2,&from,&n)==8);   /* MSG_PEEK */
    n=16;CHECK(ws_recvfrom(s,data,4,0,&from,&n)==-1 && WSAGetLastError()==10040);
    n=16;CHECK(ws_recvfrom(s,data,sizeof(data),0,&from,&n)==-1 && WSAGetLastError()==10035);
    net_socket_receive_stats(&empty,&worker);CHECK(worker==worker0+2);
    CHECK(!closesocket(peer) && !closesocket(ipx) && !closesocket(s));drain();
    puts("PASS fx-q3fps30 NET_GetPacket poll: empty nonblocking UDP and IPX receives answered without the socket worker; arrival, sender, peek and truncation unchanged");
}
/* fx-q3net2: native calls per Winsock call (Quake III's per-frame calls on
 * its nonblocking UDP sockets), and the pinned descriptor's close,
 * cleanup and termination rules. */
extern unsigned ws_test_pins(void),ws_test_pin_fallbacks(void),ws_test_pin_capacity(void);
extern void ws_test_pin_fill(int);
static unsigned q3net2_count(unsigned op) { return atomic_load(&ws_native_counts[op]); }
static void q3net2_counts_print(const char *what,unsigned calls,unsigned total)
{
    printf("CALLS fx-q3net2 %s: %u native call%s per call (FCNTL %u RECVFROM %u SENDTO %u SOCKOPT %u POLL %u CLOSE %u CLOCK %u)\n",
        what,total/calls,total/calls==1?"":"s",q3net2_count(CIUKI_SYS_FCNTL)/calls,q3net2_count(CIUKI_SYS_RECVFROM)/calls,
        q3net2_count(CIUKI_SYS_SENDTO)/calls,q3net2_count(CIUKI_SYS_SOCKOPT)/calls,q3net2_count(CIUKI_SYS_POLL)/calls,
        q3net2_count(CIUKI_SYS_CLOSE)/calls,q3net2_count(CIUKI_SYS_CLOCK_GETTIME)/calls);
}
struct q3net2_job { uintptr_t socket;int result,error;unsigned tid;_Atomic int inside,go,done; };
static _Thread_local struct q3net2_job *q3net2_self;
static void q3net2_hold(void)
{
    struct q3net2_job *j=q3net2_self;atomic_store(&j->inside,1);
    while(!atomic_load(&j->go)) { pthread_testcancel();cu_sleep(1); }
}
static void *q3net2_receiver(void *arg)
{
    struct q3net2_job *j=arg;ws_test_enter();j->tid=ws_test_tid();q3net2_self=j;
    atomic_store(&ws_receive_probe_thread,(uintptr_t)pthread_self());atomic_store(&ws_receive_probe,q3net2_hold);
    char data[64];struct ciuki_sockaddr_in from;int n=16;
    j->result=ws_recvfrom(j->socket,data,sizeof(data),0,&from,&n);j->error=WSAGetLastError();
    ws_test_exit();atomic_store(&j->done,1);return NULL;
}
static void *q3net2_closer(void *arg)
{
    struct q3net2_job *j=arg;ws_test_enter();
    j->result=closesocket(j->socket);j->error=WSAGetLastError();
    ws_test_exit();atomic_store(&j->done,1);return NULL;
}
static void *q3net2_cleaner(void *arg)
{
    struct q3net2_job *j=arg;ws_test_enter();
    j->result=WSACleanup();j->error=WSAGetLastError();
    ws_test_exit();atomic_store(&j->done,1);return NULL;
}
static void q3net2_wait(_Atomic int *flag)
{ uint64_t until=cu_now()+3000;while(!atomic_load(flag) && cu_now()<until)cu_sleep(1);CHECK(atomic_load(flag)); }
/* fx-q3net2: host time of `count` empty nonblocking receives (ASan host
 * model: the native calls are function calls into the real stack, no
 * system-call gate; a relative figure only). ns per call. */
static unsigned q3net2_poll_ns(uintptr_t s,unsigned count)
{
    char data[64];struct ciuki_sockaddr_in from;int n;
    uint64_t begin=cu_now();
    for(unsigned i=0;i<count;i++) { n=16;CHECK(ws_recvfrom(s,data,sizeof(data),0,&from,&n)==-1 && WSAGetLastError()==10035); }
    return (unsigned)((cu_now()-begin)*1000000u/count);
}
static void q3net2_call_counts(void)
{
    uintptr_t s=q3net_open(AF_INET,27960,0),ipx=q3net_open(AF_IPX,27960,0),peer=q3net_open(AF_INET,27971,0);
    CHECK(s && ipx && peer);
    char data[1500];struct ciuki_sockaddr_in from;unsigned char ipx_from[16];int n;
    struct ciuki_sockaddr_in to={.family=AF_INET,.port=PP_HTONS(27960),.address=PP_HTONL(0x7f000001)};
    const unsigned polls=64;
    /* Sys_GetPacket on an empty socket: WSAEWOULDBLOCK, one native receive. */
    ws_native_counts_clear();
    for(unsigned i=0;i<polls;i++) { n=16;CHECK(ws_recvfrom(s,data,sizeof(data),0,&from,&n)==-1 && WSAGetLastError()==10035); }
    q3net2_counts_print("empty nonblocking recvfrom",polls,ws_native_total());
    CHECK(ws_native_total()==polls && q3net2_count(CIUKI_SYS_RECVFROM)==polls);
    ws_native_counts_clear();
    for(unsigned i=0;i<polls;i++) { n=14;CHECK(ws_recvfrom(ipx,data,sizeof(data),0,ipx_from,&n)==-1 && WSAGetLastError()==10035); }
    q3net2_counts_print("empty nonblocking IPX recvfrom",polls,ws_native_total());
    CHECK(ws_native_total()==polls && q3net2_count(CIUKI_SYS_RECVFROM)==polls);
    /* Sys_SendPacket: one native send. A datagram that arrived: one receive. */
    ws_native_counts_clear();
    for(unsigned i=0;i<polls;i++)CHECK(ws_sendto(peer,"snapshot",8,0,&to,16)==8);
    q3net2_counts_print("nonblocking sendto",polls,ws_native_total());
    CHECK(ws_native_total()==polls && q3net2_count(CIUKI_SYS_SENDTO)==polls);
    struct facade_set set={.count=1,.socket={s}};struct { int32_t seconds,microseconds; } zero={0,0},second={1,0};
    CHECK(ws_select(0,&set,0,0,&second)==1);
    uint32_t pending=0;ws_native_counts_clear();
    for(unsigned i=0;i<polls;i++) CHECK(!ioctlsocket(s,0x4004667f,&pending) && pending>=8);   /* FIONREAD */
    q3net2_counts_print("ioctlsocket FIONREAD",polls,ws_native_total());
    CHECK(ws_native_total()==polls && q3net2_count(CIUKI_SYS_SOCKOPT)==polls);
    ws_native_counts_clear();
    for(unsigned i=0;i<polls;i++) { set=(struct facade_set){.count=1,.socket={s}};CHECK(ws_select(0,&set,0,0,&zero)==1 && set.socket[0]==s); }
    q3net2_counts_print("zero-timeout select",polls,ws_native_total());
    CHECK(ws_native_total()==polls && q3net2_count(CIUKI_SYS_POLL)==polls);
    /* (drain what the receive queue kept of the burst above) */
    for(;;) { n=16;if(ws_recvfrom(s,data,sizeof(data),0,&from,&n)<0) { CHECK(WSAGetLastError()==10035);break; } }
    unsigned received_calls=0,received_reads=0;
    for(unsigned i=0;i<polls;i++) {
        /* (one datagram at a time; the loopback delivers asynchronously:
         * send and wait outside the count) */
        CHECK(ws_sendto(peer,"snapshot",8,0,&to,16)==8);
        set=(struct facade_set){.count=1,.socket={s}};CHECK(ws_select(0,&set,0,0,&second)==1);
        unsigned before=ws_native_total(),reads=q3net2_count(CIUKI_SYS_RECVFROM);
        n=16;CHECK(ws_recvfrom(s,data,sizeof(data),0,&from,&n)==8 && from.port==PP_HTONS(27971));
        received_calls+=ws_native_total()-before;received_reads+=q3net2_count(CIUKI_SYS_RECVFROM)-reads;
    }
    printf("CALLS fx-q3net2 nonblocking recvfrom with a datagram: %u native call per call (RECVFROM %u)\n",received_calls/polls,received_reads/polls);
    CHECK(received_calls==polls && received_reads==polls);
    uint32_t nonblock=1;ws_native_counts_clear();
    for(unsigned i=0;i<polls;i++)CHECK(!ioctlsocket(s,(int)0x8004667eU,&nonblock));
    q3net2_counts_print("ioctlsocket FIONBIO",polls,ws_native_total());
    CHECK(!ws_native_total());
    /* A blocking socket keeps the duplicated lease (its wait is the
     * cancellation boundary): the cost every call had before fx-q3net2. */
    nonblock=0;CHECK(!ioctlsocket(s,(int)0x8004667eU,&nonblock));
    CHECK(ws_sendto(peer,"x",1,0,&to,16)==1);CHECK(ws_select(0,&(struct facade_set){.count=1,.socket={s}},0,0,&second)==1);
    ws_native_counts_clear();n=16;CHECK(ws_recvfrom(s,data,sizeof(data),0,&from,&n)==1);
    q3net2_counts_print("blocking recvfrom (duplicated lease, as every call before)",1,ws_native_total());
    CHECK(ws_native_total()==3 && q3net2_count(CIUKI_SYS_FCNTL)==1 && q3net2_count(CIUKI_SYS_CLOSE)==1);
    int timeout=30;CHECK(!ws_setsockopt(s,0xffff,0x1006,(char *)&timeout,4));
    n=16;CHECK(ws_recvfrom(s,data,sizeof(data),0,&from,&n)==-1 && WSAGetLastError()==10060);
    timeout=0;CHECK(!ws_setsockopt(s,0xffff,0x1006,(char *)&timeout,4));
    nonblock=1;CHECK(!ioctlsocket(s,(int)0x8004667eU,&nonblock));
    n=16;CHECK(ws_recvfrom(s,data,sizeof(data),0,&from,&n)==-1 && WSAGetLastError()==10035);
    const unsigned pinned_ns=q3net2_poll_ns(s,20000);
    /* A full pin table falls back to the duplicated lease, never fails. */
    unsigned fallbacks=ws_test_pin_fallbacks();ws_test_pin_fill(1);ws_native_counts_clear();
    n=16;CHECK(ws_recvfrom(s,data,sizeof(data),0,&from,&n)==-1 && WSAGetLastError()==10035);
    CHECK(ws_native_total()==3 && ws_test_pin_fallbacks()==fallbacks+1);
    /* The same calls on the duplicated lease (the full table forces it):
     * the per-call cost before fx-q3net2, measured on the unchanged lease
     * path (the old select also read the clock once). */
    ws_native_counts_clear();
    for(unsigned i=0;i<polls;i++) { n=16;CHECK(ws_recvfrom(s,data,sizeof(data),0,&from,&n)==-1 && WSAGetLastError()==10035); }
    q3net2_counts_print("before (duplicated lease) empty recvfrom",polls,ws_native_total());
    CHECK(ws_native_total()==3*polls);
    {
        const unsigned leased_ns=q3net2_poll_ns(s,20000);
        printf("NS fx-q3net2 empty nonblocking recvfrom (ASan host model, no gate): pinned %u ns, duplicated lease %u ns per call; "
               "12 polls a frame: %u ns before, %u ns after\n",pinned_ns,leased_ns,12u*leased_ns,12u*pinned_ns);
    }
    ws_native_counts_clear();
    for(unsigned i=0;i<polls;i++)CHECK(ws_sendto(peer,"x",1,0,&to,16)==1);
    q3net2_counts_print("before (duplicated lease) sendto",polls,ws_native_total());
    CHECK(ws_native_total()==3*polls);
    ws_native_counts_clear();
    for(unsigned i=0;i<polls;i++) CHECK(!ioctlsocket(s,0x4004667f,&pending));
    q3net2_counts_print("before (duplicated lease) FIONREAD",polls,ws_native_total());
    CHECK(ws_native_total()==3*polls);
    ws_test_pin_fill(0);CHECK(!ws_test_pins() && !ws_test_leases());
    for(;;) { n=16;if(ws_recvfrom(s,data,sizeof(data),0,&from,&n)<0) { CHECK(WSAGetLastError()==10035);break; } }
    CHECK(!closesocket(peer) && !closesocket(ipx) && !closesocket(s));drain();
    puts("PASS fx-q3net2 per-frame calls: nonblocking recvfrom/sendto, FIONREAD and zero-timeout select make one native call, FIONBIO none; blocking calls and a full pin table keep the duplicated lease (3 calls)");
}
static void q3net2_close_rules(void)
{
    unsigned fds=facade_fd_count();
    /* closesocket from another thread while a nonblocking receive holds the
     * pin: the close waits for it, the descriptor is neither closed nor
     * reused meanwhile, and the receive reports WSAEINTR. */
    struct q3net2_job rx={.socket=q3net_open(AF_INET,27980,0)},closer={0};CHECK(rx.socket);
    int native_fd=ws_test_socket_fd(rx.socket);CHECK(native_fd>=0);
    pthread_t receiver,close_thread;CHECK(!pthread_create(&receiver,NULL,q3net2_receiver,&rx));
    q3net2_wait(&rx.inside);CHECK(ws_test_pins()==1);
    closer.socket=rx.socket;CHECK(!pthread_create(&close_thread,NULL,q3net2_closer,&closer));
    uint64_t until=cu_now()+3000;while(ws_test_socket_fd(rx.socket)>=0 && cu_now()<until)cu_sleep(1);
    cu_sleep(30);CHECK(!atomic_load(&closer.done));
    sys_prot_t f=sys_arch_protect();bool open=client.fds[native_fd].object!=NULL;sys_arch_unprotect(f);CHECK(open);
    uintptr_t other=ws_socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);CHECK(other!=UINTPTR_MAX && ws_test_socket_fd(other)!=native_fd);
    CHECK(ws_recvfrom(rx.socket,(char *)&fds,1,0,0,0)==-1 && WSAGetLastError()==10038);
    atomic_store(&rx.go,1);CHECK(!pthread_join(receiver,NULL) && !pthread_join(close_thread,NULL));
    CHECK(rx.result==-1 && rx.error==10004 && closer.result==0);
    CHECK(!ws_test_pins() && !ws_test_leases() && !closesocket(other));drain();CHECK(facade_fd_count()==fds);
    puts("PASS fx-q3net2 closesocket from another thread waits for a pinned receive: descriptor kept and not reused, receive WSAEINTR, close 0");
    /* A thread terminated inside its pinned call (TerminateThread, kernel32's
     * cleanup callout): its pin is dropped and the close completes. */
    struct q3net2_job victim={.socket=q3net_open(AF_INET,27981,0)};CHECK(victim.socket);
    pthread_t worker;CHECK(!pthread_create(&worker,NULL,q3net2_receiver,&victim));
    q3net2_wait(&victim.inside);
    void *status=0;CHECK(!pthread_cancel(worker) && !pthread_join(worker,&status) && status==PTHREAD_CANCELED);
    atomic_store(&ws_receive_probe,NULL);CHECK(ws_test_pins()==1);
    ws_test_terminated(victim.tid);CHECK(!ws_test_pins());
    CHECK(!closesocket(victim.socket));drain();CHECK(facade_fd_count()==fds);
    puts("PASS fx-q3net2 a thread terminated inside a pinned call: thread cleanup drops the pin, closesocket completes");
    /* Final WSACleanup from another thread while a receive holds a pin:
     * cleanup waits for it before closing descriptors, the receive reports
     * WSAEINTR, and Winsock restarts cleanly. */
    struct q3net2_job held={.socket=q3net_open(AF_INET,27982,0)},cleaner={0};CHECK(held.socket);
    pthread_t holder,cleaner_thread;CHECK(!pthread_create(&holder,NULL,q3net2_receiver,&held));
    q3net2_wait(&held.inside);
    CHECK(!pthread_create(&cleaner_thread,NULL,q3net2_cleaner,&cleaner));
    until=cu_now()+3000;while(!ws_test_draining() && cu_now()<until)cu_sleep(1);CHECK(ws_test_draining());
    cu_sleep(30);CHECK(!atomic_load(&cleaner.done));
    atomic_store(&held.go,1);CHECK(!pthread_join(holder,NULL) && !pthread_join(cleaner_thread,NULL));
    CHECK(held.result==-1 && held.error==10004 && cleaner.result==0);
    CHECK(!ws_test_pins() && !ws_test_leases());drain();CHECK(facade_fd_count()==fds);
    CHECK(!ws_test_startup());
    puts("PASS fx-q3net2 final WSACleanup waits for a pinned receive before closing descriptors, receive WSAEINTR, restart");
    /* WSACancelBlockingCall cancels blocking calls only: a nonblocking call
     * is never the thread's blocking call (WSAEINVAL, nothing cancelled). */
    uintptr_t u=q3net_open(AF_INET,27983,0);CHECK(u);char byte;int n=16;struct ciuki_sockaddr_in from;
    CHECK(WSACancelBlockingCall()==-1 && WSAGetLastError()==10022);
    CHECK(ws_recvfrom(u,&byte,1,0,&from,&n)==-1 && WSAGetLastError()==10035 && !WSAIsBlocking());
    CHECK(!closesocket(u));drain();CHECK(facade_fd_count()==fds);
    puts("PASS fx-q3net2 WSACancelBlockingCall leaves nonblocking calls alone (WSAEINVAL), WSAIsBlocking false");
}
static void q3net_tests(void)
{
    unsigned fds=facade_fd_count();ws_test_enter();CHECK(!ws_test_startup());
    q3net_addresses();q3net_invalid_addresses();q3net_discovery();q3net_frame_poll();
    q3net2_call_counts();q3net2_close_rules();
    CHECK(!ws_test_leases() && !WSACleanup());ws_test_exit();
    CHECK(facade_fd_count()==fds && !ws_test_allocations() && !ws_test_pointer_tables());
    puts("PASS fx-q3net socket/lease/allocation/pointer-table baseline restored");
}
