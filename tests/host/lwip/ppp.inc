/* Wire peer for the production PPPoS engine, without a second IP stack.
 * Exercises actual PPP -> ip4_input -> native socket and reverse traffic.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/net_ppp.h>
static uint32_t ppp_test_token;
static unsigned ppp_peer_lcp,ppp_peer_ipcp,ppp_pap,ppp_ip_out;
static bool ppp_reject_auth;
static uint8_t ppp_frame[4096];static unsigned ppp_used;static bool ppp_escaped;
static unsigned ppp_fcs(unsigned fcs,unsigned byte)
{ fcs^=byte;for (unsigned b=0;b<8;b++) fcs=fcs&1?(fcs>>1)^0x8408:fcs>>1;return fcs; }
static void ppp_inject(unsigned protocol,const uint8_t *data,unsigned bytes)
{
    uint8_t plain[1600],wire[3300];CHECK(bytes+6<sizeof(plain));plain[0]=0xff;plain[1]=3;put16(plain+2,protocol);memcpy(plain+4,data,bytes);
    unsigned fcs=0xffff;for (unsigned i=0;i<bytes+4;i++) fcs=ppp_fcs(fcs,plain[i]);fcs^=0xffff;plain[bytes+4]=(uint8_t)fcs;plain[bytes+5]=(uint8_t)(fcs>>8);
    unsigned used=0;wire[used++]=0x7e;
    for (unsigned i=0;i<bytes+6;i++) { unsigned c=plain[i];if (c<32 || c==0x7e || c==0x7d) { wire[used++]=0x7d;wire[used++]=(uint8_t)(c^32); }else wire[used++]=(uint8_t)c; }
    wire[used++]=0x7e;
    for (unsigned at=0;at<used;) { struct ciuki_ppp_data q={.version=1,.size=sizeof(q),.token=ppp_test_token};q.length=used-at;if (q.length>sizeof(q.data)) q.length=sizeof(q.data);memcpy(q.data,wire+at,q.length);CHECK(!net_ppp_control(&client,COM_PPP_INPUT,&q,sizeof(q)));at+=q.length; }
}
static void ppp_reply(unsigned protocol,unsigned code,const uint8_t *request,unsigned bytes)
{ uint8_t reply[1600];CHECK(bytes<=sizeof(reply));memcpy(reply,request,bytes);reply[0]=(uint8_t)code;ppp_inject(protocol,reply,bytes); }
static void ppp_peer_packet(const uint8_t *frame,unsigned bytes)
{
    CHECK(bytes>=4);unsigned fcs=0xffff;for (unsigned i=0;i<bytes;i++) fcs=ppp_fcs(fcs,frame[i]);CHECK(fcs==0xf0b8);bytes-=2;
    unsigned at=frame[0]==0xff?2:0;CHECK(bytes>at);unsigned protocol=frame[at++];if (!(protocol&1)) { CHECK(bytes>at);protocol=protocol*256+frame[at++]; }
    const uint8_t *data=frame+at;bytes-=at;
    if (protocol==0x21) { CHECK(bytes>=31 && data[0]==0x45 && data[9]==17 && get16(data+22)==41002 && !memcmp(data+28,"OUT",3));ppp_ip_out++;return; }
    CHECK(bytes>=4 && get16(data+2)==bytes);
    if (protocol==0xc021) {
        if (data[0]==1) {
            ppp_reply(protocol,2,data,bytes);
            if (!ppp_peer_lcp++) { const uint8_t peer[]={1,91,0,8,3,4,0xc0,0x23};ppp_inject(protocol,peer,sizeof(peer)); }
        } else if (data[0]==5) ppp_reply(protocol,6,data,bytes);
        else if (data[0]==9) ppp_reply(protocol,10,data,bytes);
        return;
    }
    if (protocol==0xc023 && data[0]==1) {
        CHECK(bytes==4+1+13+1+6 && data[4]==13 && !memcmp(data+5,"DOMAIN\\tester",13) && data[18]==6 && !memcmp(data+19,"secret",6));ppp_pap++;
        uint8_t response[]={ppp_reject_auth?3:2,data[1],0,5,0};ppp_inject(protocol,response,sizeof(response));return;
    }
    if (protocol==0x8021 && data[0]==1) {
        ppp_reply(protocol,2,data,bytes);
        if (!ppp_peer_ipcp++) { const uint8_t peer[]={1,92,0,10,3,6,172,16,1,1};ppp_inject(protocol,peer,sizeof(peer)); }
    }
}
static void ppp_drain(void)
{
    for (unsigned batch=0;batch<16;batch++) {
        struct ciuki_ppp_data q={.version=1,.size=sizeof(q),.token=ppp_test_token,.length=CIUKI_PPP_CHUNK};
        int e=net_ppp_control(&client,COM_PPP_OUTPUT,&q,sizeof(q));if (e==-ENOTCONN) return;CHECK(!e);
        if (!q.length) return;
        for (unsigned i=0;i<q.length;i++) {
            unsigned c=q.data[i];
            if (c==0x7e) { if (ppp_used) ppp_peer_packet(ppp_frame,ppp_used);ppp_used=0;ppp_escaped=false;continue; }
            if (c==0x7d) { ppp_escaped=true;continue; }if (ppp_escaped) { c^=32;ppp_escaped=false; }
            CHECK(ppp_used<sizeof(ppp_frame));ppp_frame[ppp_used++]=(uint8_t)c;
        }
    }
}
static struct ciuki_ppp_status ppp_status(void)
{ struct ciuki_ppp_status s={.version=1,.size=sizeof(s),.token=ppp_test_token};CHECK(!net_ppp_control(&client,COM_PPP_STATUS,&s,sizeof(s)));return s; }
static struct ciuki_ppp_status ppp_wait(unsigned state)
{
    uint64_t end=cu_now()+15000;struct ciuki_ppp_status s;
    do { ppp_drain();s=ppp_status();if (s.state==state) return s;CHECK(cu_now()<end);cu_sleep(1); }while (1);
}
static void ppp_begin(bool reject)
{
    ppp_peer_lcp=ppp_peer_ipcp=ppp_pap=ppp_ip_out=ppp_used=0;ppp_escaped=false;ppp_reject_auth=reject;
    struct ciuki_ppp_config c={.version=1,.size=sizeof(c),.flags=CIUKI_PPP_DEFAULT_ROUTE,.authentication=CIUKI_PPP_AUTH_PAP,.address=PP_HTONL(0xac100102),.dns={PP_HTONL(0xc0000235),0}};
    strcpy(c.username,"DOMAIN\\tester");strcpy(c.password,"secret");CHECK(!net_ppp_control(&client,COM_PPP_START,&c,sizeof(c)) && c.token);ppp_test_token=c.token;
}
static void dialup_ppp_tests(void)
{
    ppp_begin(false);struct ciuki_ppp_status s=ppp_wait(CIUKI_PPP_CONNECTED);CHECK(s.address==PP_HTONL(0xac100102) && s.peer==PP_HTONL(0xac100101) && ppp_pap==1);
    struct ciuki_net_routes routes;CHECK(!net_route_snapshot(&routes));bool routed=false;
    for (unsigned i=0;i<routes.count;i++) if (!routes.routes[i].mask && routes.routes[i].interface_address==s.address) routed=true;CHECK(routed);
    struct ciuki_ppp_status forged=s;CHECK(net_ppp_control(&routes,COM_PPP_STATUS,&forged,sizeof(forged))==-EINVAL);forged.token--;CHECK(net_ppp_control(&client,COM_PPP_STATUS,&forged,sizeof(forged))==-EINVAL);
    int socket=net_socket_create(&client,AF_INET,SOCK_DGRAM|SOCK_NONBLOCK,0);CHECK(socket>=0);
    struct ciuki_sockaddr_in local={.family=AF_INET,.port=PP_HTONS(41001),.address=PP_HTONL(0xac100102)};CHECK(!net_socket_bind(&client,socket,&local,NULL));
    uint8_t packet[31]={0};packet[0]=0x45;put16(packet+2,sizeof(packet));packet[8]=64;packet[9]=17;put32(packet+12,0xac100101);put32(packet+16,0xac100102);uint16_t sum=inet_chksum(packet,20);memcpy(packet+10,&sum,2);put16(packet+20,41002);put16(packet+22,41001);put16(packet+24,11);memcpy(packet+28,"IN!",3);ppp_inject(0x21,packet,sizeof(packet));
    char data[16]={0};struct ciuki_sockaddr_in from;int got=-EAGAIN;for (unsigned i=0;i<1000 && got==-EAGAIN;i++) { got=net_socket_io(&client,socket,data,sizeof(data),MSG_DONTWAIT,&from,false,NULL);if (got==-EAGAIN) cu_sleep(1); }
    CHECK(got==3 && !memcmp(data,"IN!",3) && from.address==PP_HTONL(0xac100101));
    struct ciuki_sockaddr_in remote={.family=AF_INET,.port=PP_HTONS(41002),.address=PP_HTONL(0xac100101)};CHECK(net_socket_io(&client,socket,"OUT",3,0,&remote,true,NULL)==3);ppp_drain();CHECK(ppp_ip_out==1);
    s=ppp_status();CHECK(s.received && s.transmitted);CHECK(!net_ppp_control(&client,COM_PPP_STOP,&s,sizeof(s)));(void)ppp_wait(CIUKI_PPP_IDLE);CHECK(!file_close(&client,socket));net_ppp_detach(&client);
    CHECK(!net_route_snapshot(&routes));for (unsigned i=0;i<routes.count;i++) CHECK(routes.routes[i].interface_address!=PP_HTONL(0xac100102));
    ppp_begin(true);s=ppp_wait(CIUKI_PPP_FAILED);CHECK(s.error==-EACCES && !s.address);net_ppp_detach(&client);CHECK(tcpip_callback_wait(core_barrier,NULL)==ERR_OK);
    puts("PASS Dial-Up PPP: real LCP/PAP/IPCP, native UDP receive/send over PPPoS, default-route restoration, stale ownership, authentication failure");
}
