/* SPDX-License-Identifier: MIT; MS-BRWS replication via MS-RAP NetServerEnum2. */
#include "browse_client.h"
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
static unsigned r16(const uint8_t *p) { return p[0]|(unsigned)p[1]<<8; }
static uint32_t r32(const uint8_t *p) { return r16(p)|(uint32_t)r16(p+2)<<16; }
static void w16(uint8_t *p,unsigned n) { p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8); }
static void w32(uint8_t *p,uint32_t n) { w16(p,n);w16(p+2,n>>16); }
void ns_sync_init(struct ns_sync *s) { memset(s,0,sizeof(*s));s->fd=-1; }
void ns_sync_close(struct ns_sync *s) { if (s->fd>=0) close(s->fd);s->fd=-1;s->pending=s->received=s->target=s->sent=0;s->state=0; }
static uint8_t *request(struct ns_sync *s,unsigned cmd,unsigned words,size_t bytes)
{
    uint8_t *p=s->output+4;size_t n=35+words*2+bytes;
    memset(s->output,0,n+4);s->output[2]=(uint8_t)(n>>8);s->output[3]=(uint8_t)n;
    memcpy(p,"\xffSMB",4);p[4]=(uint8_t)cmd;p[9]=0x18;w16(p+10,0x4001);w16(p+24,s->tid);w16(p+28,s->uid);w16(p+30,++s->mid);p[32]=(uint8_t)words;w16(p+33+2*words,(unsigned)bytes);
    s->sent=0;s->pending=n+4;s->received=s->target=0;return p+33;
}
static void next_request(struct ns_sync *s)
{
    uint8_t *p;
    if (s->state==2) { p=request(s,0x72,0,12);memcpy(p+2,"\2NT LM 0.12",12); } /* l10n-ignore: SMB/RAP protocol data or stored defaults */
    else if (s->state==3) {
        p=request(s,0x73,13,20);p[0]=255;w16(p+4,NS_PACKET);w16(p+6,1);w16(p+8,1);w16(p+14,1);w32(p+22,0x54);
        memcpy(p+28,"\0\0\0CiukiOS\0CiukiOS\0",19);
    } else if (s->state==4) {
        char unc[64];snprintf(unc,sizeof(unc),"\\\\%s\\IPC$",s->name);size_t n=strlen(unc)+1;
        p=request(s,0x75,4,1+n+6);p[0]=255;w16(p+6,1);memcpy(p+11,unc,n);memcpy(p+11+n,"?????",6);
    } else {
        uint8_t param[64]={0};w16(param,104);memcpy(param+2,"WrLehDz\0B16BBDz\0",16);w16(param+18,1);w16(param+20,NS_PACKET-256); /* l10n-ignore: SMB/RAP protocol data or stored defaults */
        w32(param+22,s->state==6 ? 0x80000000u : 0xffffffffu);strcpy((char *)param+26,s->group);size_t pn=27+strlen(s->group);
        p=request(s,0x25,14,13+pn);w16(p,(unsigned)pn);w16(p+4,8);w16(p+6,NS_PACKET-256);w16(p+18,(unsigned)pn);w16(p+20,76);memcpy(p+30,"\\PIPE\\LANMAN",13);memcpy(p+43,param,pn);
    }
}
int ns_sync_start(struct ns_sync *s,uint32_t address,const char *name,const struct ns_config *c,uint64_t now)
{
    if (s->fd>=0 || now<s->next || !ns_name_valid(name,15) || ns_equal(name,c->computer)) return 0;
    ns_sync_close(s);s->fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK,0);if (s->fd<0) { s->next=now+30000;return -1; }
    s->state=1;s->connected=0;s->uid=s->tid=0;strcpy(s->name,name);strcpy(s->group,c->workgroup);strcpy(s->computer,c->computer);s->address=address;s->deadline=now+10000;s->next=now+30000;
    struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(139),.sin_addr={.s_addr=address}};
    if (connect(s->fd,(const void *)&a,sizeof(a)) && errno!=EINPROGRESS) { ns_sync_close(s);return -1; }
    memset(s->output,0,72);s->output[0]=0x81;s->output[3]=68;ns_nb_name(s->output+4,name,0x20);ns_nb_name(s->output+38,c->computer,0);s->pending=72;return 1;
}
static int list(struct ns_sync *s,struct ns_browser *b,const uint8_t *p,size_t n,uint64_t now)
{
    if (n<55 || p[32]!=10) return -1;size_t pc=r16(p+39),po=r16(p+41),dc=r16(p+45),dof=r16(p+47);
    if (pc<8 || po<55 || po>n || pc>n-po || dof<55 || dof>n || dc>n-dof || r16(p+33)!=pc || r16(p+35)!=dc || r16(p+43) || r16(p+49)) return -1;
    const uint8_t *param=p+po,*data=p+dof;unsigned code=r16(param),count=r16(param+4),converter=r16(param+2);
    if ((code && code!=234) || count>NS_PEERS || count*26u>dc) return -1;
    /* Validate the whole list before mutating the shared cache. */
    for (unsigned i=0;i<count;i++) {
        /* MS-RAP NetServerInfo1: the high comment word is arbitrary. */
        const uint8_t *r=data+26*i;unsigned off=r16(r+22);if (!memchr(r,0,16) || !ns_name_valid((const char *)r,15) || off<converter || off-converter>=dc || !memchr(data+off-converter,0,dc-(off-converter)) || strlen((const char *)data+off-converter)>42) return -1;
    }
    struct ns_peer *peers=s->state==6 ? b->groups : b->peers;
    for (unsigned i=0;i<count;i++) {
        const uint8_t *r=data+26*i;unsigned slot=NS_PEERS;
        for (unsigned j=0;j<NS_PEERS;j++) if (ns_equal(peers[j].name,(const char *)r) && (s->state==6 || ns_equal(peers[j].group,s->group))) { slot=j;break; }
        if (slot==NS_PEERS) for (unsigned j=0;j<NS_PEERS;j++) if (!peers[j].name[0]) { slot=j;break; }
        if (slot==NS_PEERS) break;
        struct ns_peer *d=&peers[slot];strcpy(d->name,(const char *)r);strcpy(d->comment,(const char *)data+r16(r+22)-converter);d->types=r32(r+18);if (s->state!=6) strcpy(d->group,s->group);d->expires=now+900000;
        if (ns_equal(d->name,s->name)) d->address=s->address;
    }return 1;
}
int ns_sync_response(struct ns_sync *s,struct ns_browser *b,const uint8_t *p,size_t n,uint64_t now)
{
    if (n<35 || n>NS_PACKET || memcmp(p,"\xffSMB",4) || !(p[9]&0x80) || r16(p+30)!=s->mid || r32(p+5) || p[32]*2u+35u>n) return -1;
    unsigned expected=s->state==2 ? 0x72 : s->state==3 ? 0x73 : s->state==4 ? 0x75 : 0x25;
    if (p[4]!=expected) return -1;
    if (s->state==2 && (p[32]!=17 || r16(p+33)==65535 || (p[35]&8))) return -1; /* no mandatory signing for anonymous browse */
    if (s->state==3) { s->uid=(uint16_t)r16(p+28);if (p[32]<3 || !s->uid) return -1; }
    if (s->state==4) { s->tid=(uint16_t)r16(p+24);if (p[32]<3 || !s->tid) return -1; }
    int changed=s->state>=5 ? list(s,b,p,n,now) : 0;if (changed<0) return -1;
    if (s->state==6) { ns_sync_close(s);s->next=now+600000;return changed; }
    s->state++;next_request(s);return changed;
}
int ns_sync_step(struct ns_sync *s,struct ns_browser *b,uint64_t now)
{
    if (s->fd<0) return 0;if (now>=s->deadline) { ns_sync_close(s);return -1; }
    if (!s->connected) {
        struct pollfd fd={.fd=s->fd,.events=POLLOUT};if (poll(&fd,1,0)<=0) return 0;
        int e=0;socklen_t size=sizeof(e);if ((fd.revents&(POLLHUP|POLLERR|POLLNVAL)) || getsockopt(s->fd,SOL_SOCKET,SO_ERROR,&e,&size) || e) { ns_sync_close(s);return -1; }s->connected=1;
    }
    if (s->pending) {
        ssize_t n=send(s->fd,s->output+s->sent,s->pending-s->sent,MSG_NOSIGNAL);
        if (n<0 && (errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR)) return 0;
        if (n<=0) { ns_sync_close(s);return -1; }s->sent+=(size_t)n;if (s->sent<s->pending) return 0;s->pending=s->sent=0;
    }
    if (!s->target) s->target=4;
    ssize_t n=recv(s->fd,s->input+s->received,s->target-s->received,0);
    if (n<0 && (errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR)) return 0;
    if (n<=0) { ns_sync_close(s);return -1; }s->received+=(size_t)n;if (s->received<s->target) return 0;
    if (s->target==4) {
        size_t size=(size_t)s->input[1]<<16|(size_t)s->input[2]<<8|s->input[3];
        if (s->state==1) { if (s->input[0]!=0x82 || size) { ns_sync_close(s);return -1; }s->state=2;next_request(s);return 0; }
        if (s->input[0] || size<35 || size>NS_PACKET) { ns_sync_close(s);return -1; }s->target=4+size;return 0;
    }
    int changed=ns_sync_response(s,b,s->input+4,s->target-4,now);if (changed<0) ns_sync_close(s);return changed;
}
