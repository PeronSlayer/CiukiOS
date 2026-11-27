/* SPDX-License-Identifier: MIT
 * Exercise production framing with real stream sockets; no network bind. */
#include <sys/socket.h>
#include <unistd.h>
/* This sandbox denies sendto even for AF_UNIX. write has identical stream
 * transfer semantics here; the fixture never exercises a broken peer. */
static ssize_t stream_send(int fd,const void *data,size_t n,int flags)
{ (void)flags;return write(fd,data,n); }
#define send stream_send
#include "../../../apps/netshare/daemon.c"
#undef send
#include <assert.h>
static void flush(struct client *c,int peer)
{
    size_t n=c->pending;uint8_t *copy=malloc(n);assert(copy);
    while (c->pending) assert(!transmit(c));size_t got=0;
    while (got<n) { ssize_t bytes=read(peer,copy+got,n-got);assert(bytes>0);got+=(size_t)bytes; }
    assert(copy[0]==0 && !memcmp(copy+4,"\xffSMB",4) && copy[36]==17);free(copy);
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);int pair[2];assert(!socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK,0,pair));
    struct client *c=calloc(1,sizeof(*c));struct ns_browser *b=calloc(1,sizeof(*b));struct ns_config *config=calloc(1,sizeof(*config));assert(c && b && config);ns_defaults(config);
    c->fd=pair[0];uint8_t challenge[8]={1,2,3,4,5,6,7,8};ns_session_init(&c->session,challenge);
    uint8_t wire[51]={0};wire[3]=47;memcpy(wire+4,"\xffSMB",4);wire[8]=0x72;wire[36]=0;wire[37]=12;memcpy(wire+39,"\2NT LM 0.12",12);
    for (size_t i=0;i<sizeof(wire);i++) { assert(write(pair[1],wire+i,1)==1);assert(!receive(c,config,b));if (i+1<sizeof(wire)) assert(!c->pending); }
    assert(c->pending && c->session.negotiated);flush(c,pair[1]);
    /* Two records in a single stream write: receive consumes only one. */
    ns_session_close(&c->session);ns_session_init(&c->session,challenge);
    uint8_t combined[102];memcpy(combined,wire,51);memcpy(combined+51,wire,51);assert(write(pair[1],combined,102)==102);
    while (!c->pending) assert(!receive(c,config,b));flush(c,pair[1]);assert(!c->received);
    ns_session_close(&c->session);ns_session_init(&c->session,challenge);while (!c->pending) assert(!receive(c,config,b));flush(c,pair[1]);
    /* RFC 1002 called/calling names precede SMB on port 139. */
    ns_session_close(&c->session);ns_session_init(&c->session,challenge);c->netbios=1;
    uint8_t request[72]={0x81,0,0,68};ns_nb_name(request+4,"CIUKIOS",0x20);ns_nb_name(request+38,"CLIENT",0);
    assert(write(pair[1],request,72)==72);while (!c->pending) assert(!receive(c,config,b));assert(c->session_ready && c->output[0]==0x82 && c->pending==4);
    assert(!transmit(c));uint8_t positive[4];assert(read(pair[1],positive,4)==4 && positive[0]==0x82);
    uint8_t bad[4]={0,1,255,255};assert(write(pair[1],bad,4)==4);assert(receive(c,config,b)==-1);
    /* fx-bc-nw3: another called name (an NCB program's) is retargeted to the
     * kernel NetBIOS engine's port on the accepting address (RFC 1002
     * 4.3.5), and the connection ends after the answer. */
    {
        int other[2];assert(!socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK,0,other));
        struct client *r=calloc(1,sizeof(*r));assert(r);r->fd=other[0];r->netbios=1;r->local=htonl(0x0a000001u);ns_session_init(&r->session,challenge);
        uint8_t call[72]={0x81,0,0,68};ns_nb_name(call+4,"GAMEHOST",0);ns_nb_name(call+38,"PLAYER",0);
        assert(write(other[1],call,72)==72);while (!r->pending) assert(!receive(r,config,b));
        assert(!r->session_ready && r->pending==10 && r->output[0]==0x84 && r->output[3]==6);
        assert(!memcmp(r->output+4,&r->local,4) && r->output[8]==(7139>>8) && r->output[9]==(7139&255));
        assert(transmit(r)==-1);uint8_t answer[10];assert(read(other[1],answer,10)==10 && answer[0]==0x84);
        uint8_t reply[10];int good=1;
        assert(ns_session_reply(config,"GAMEHOST       \0",0,reply,&good)==5 && !good && reply[0]==0x83 && reply[4]==0x82);
        char server[16];memset(server,' ',15);memcpy(server,config->computer,strlen(config->computer));server[15]=0x20;
        assert(ns_session_reply(config,server,htonl(0x0a000001u),reply,&good)==4 && good && reply[0]==0x82);
        disconnect(r);close(other[1]);free(r);
    }
    /* fx-net-scope review MEDIUM 2: only a connected cable session in
     * 169.254.55.0/30 becomes a sharing link; an ISP dial-up or VPN address
     * never does, and nothing is served with no link at all. */
    struct link cable;memset(&cable,0,sizeof(cable));
    uint32_t host=htonl(0xa9fe3701u),guest=htonl(0xa9fe3702u),isp=htonl(0xc6336409u),tunnel=htonl(0x0a080002u),server=htonl(0x0a080001u);
    assert(!cable_link(0,host,guest,&cable));                 /* cable not connected, ISP dial-up, VPN */
    assert(!cable_link(1,isp,htonl(0xc6336401u),&cable) && !cable_link(1,tunnel,server,&cable));
    assert(!cable_link(1,host,isp,&cable) && !cable_link(1,host,host,&cable) && !cable_link(1,htonl(0xa9fe3705u),guest,&cable));
    assert(cable_link(1,host,guest,&cable) && cable.address==host && cable.broadcast==guest && cable.mask==htonl(0xfffffffcu));
    struct link set[1]={cable};
    assert(link_for(set,1,guest)==&set[0] && !link_for(set,0,guest));
    disconnect(c);close(pair[1]);free(c);free(b);free(config);
    puts("PASS SMB transport: one-byte fragments, coalesced records, output ownership, RFC 1002 session handshake and oversized-frame refusal");return 0;
}
