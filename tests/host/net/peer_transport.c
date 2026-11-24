/* fx-peerqual harness transport over Linux sockets for peer_client_test.c.
 * It follows the kernel transport (src/kernel/net/network_tcp.c open_tcp and
 * netbios_name) with the same production NBNS codec: IPv4 literal or NetBIOS
 * name (h-node: WINS, then broadcast, three tries of 500 ms each), TCP 445
 * first, then TCP 139 with an RFC 1002 session request (called name
 * <server><20>, calling name CIUKIOS<00>). SPDX-License-Identifier: MIT */
#include "../../../apps/files/smb_client.h"
#include "../../../src/kernel/net/network_name.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <unistd.h>
static const char *env(const char *name,const char *fallback) { const char *v=getenv(name); return v&&*v ? v : fallback; }
#include <stdio.h>
/* PEER_TRACE=1: one stderr line per SMB frame (command, NT status, flags2)
 * and per NBNS reply, for diagnosing a refusal; no payload is printed. */
struct peer_tcp { int fd; size_t in_left; uint8_t in_head[13]; size_t in_have; };
static int tracing(void) { return getenv("PEER_TRACE") && *getenv("PEER_TRACE")=='1'; }
static void trace_frame(const char *dir,const uint8_t *f,size_t n)
{
    if(n<13 || f[4]!=0xff) { fprintf(stderr,"trace %s nbt type %02x len %zu\n",dir,f[0],n); return; }
    fprintf(stderr,"trace %s smb cmd %02x status %02x%02x%02x%02x flags %02x\n",dir,f[8],f[12],f[11],f[10],f[9],f[13-0]);
}
unsigned peer_by_wins,peer_by_broadcast,peer_sessions_139,peer_sessions_445;
static int timeouts(int fd)
{
    struct timeval t={10,0}; int one=1;
    if(setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof(t)) || setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&t,sizeof(t))) return -errno;
    (void)setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&one,sizeof(one)); return 0;
}
static int send_bytes(void *ctx,const void *p,size_t n)
{
    struct peer_tcp *t=ctx;
    if(tracing() && n>=13) trace_frame("send",p,n);
    for(;;) { ssize_t k=send(t->fd,p,n,MSG_NOSIGNAL); if(k>=0) return (int)k; if(errno==EINTR) continue;
        return errno==EAGAIN||errno==EWOULDBLOCK ? -ETIMEDOUT : -errno; }
}
static int recv_bytes(void *ctx,void *p,size_t n)
{
    struct peer_tcp *t=ctx;
    for(;;) { ssize_t k=recv(t->fd,p,n,0);
        if(k>0 && tracing()) for(ssize_t i=0;i<k;i++) {
            uint8_t b=((uint8_t *)p)[i];
            if(t->in_left) { t->in_left--; if(t->in_have<sizeof(t->in_head)) t->in_head[t->in_have++]=b; if(!t->in_left) { trace_frame("recv",t->in_head,t->in_have); t->in_have=0; } continue; }
            t->in_head[t->in_have++]=b;
            if(t->in_have==4) { t->in_left=((size_t)t->in_head[1]&1)<<16|(size_t)t->in_head[2]<<8|t->in_head[3]; if(!t->in_left) { trace_frame("recv",t->in_head,4); t->in_have=0; } }
            if(!t->in_left && t->in_have>=4) t->in_have=0;
        }
        if(k>=0) return (int)k; if(errno==EINTR) continue;
        return errno==EAGAIN||errno==EWOULDBLOCK ? -ETIMEDOUT : -errno; }
}
static int exact(struct peer_tcp *t,uint8_t *p,unsigned n,int out)
{
    while(n) { int r=out ? send_bytes(t,p,n) : recv_bytes(t,p,n); if(r<=0) return r ? r : -ECONNRESET; p+=r; n-=(unsigned)r; }
    return 0;
}
static void encode_name(uint8_t out[34],const char *name,unsigned suffix)
{
    out[0]=32; unsigned n=(unsigned)strlen(name);
    for(unsigned i=0;i<16;i++) { unsigned c=i==15 ? suffix : i<n ? (unsigned)(name[i]>='a'&&name[i]<='z' ? name[i]-32 : name[i]) : ' ';
        out[1+2*i]=(uint8_t)('A'+(c>>4)); out[2+2*i]=(uint8_t)('A'+(c&15)); }
    out[33]=0;
}
/* One NBNS name query in the h-node order; the codec is production code. */
int peer_nbns(const char *name,unsigned suffix,uint32_t *address,int *by_wins)
{
    uint8_t query[128],reply[1536]; uint32_t wins[1],targets[13]; unsigned servers=0;
    if(getenv("PEER_WINS")) { wins[0]=inet_addr(getenv("PEER_WINS")); servers=1; }
    unsigned steps=network_name_order(8,wins,servers,inet_addr(env("PEER_BCAST","255.255.255.255")),targets);
    unsigned bytes=network_name_query(query,(uint16_t)(getpid()^suffix),name,"");
    if(!bytes) return -EINVAL;
    if(suffix!=0x20) { /* the codec asks for <20>; re-encode the 16th byte for other services */
        query[13+30]=(uint8_t)('A'+(suffix>>4)); query[14+30]=(uint8_t)('A'+(suffix&15)); }
    int fd=socket(AF_INET,SOCK_DGRAM,0),one=1; if(fd<0) return -errno;
    setsockopt(fd,SOL_SOCKET,SO_BROADCAST,&one,sizeof(one));
    int e=-ENOENT;
    for(unsigned attempt=0;attempt<3*steps;attempt++) {
        uint32_t target=targets[attempt/3]; int flood=target==inet_addr(env("PEER_BCAST","255.255.255.255"));
        if(flood) query[3]|=0x10; else query[3]&=(uint8_t)~0x10u;
        struct sockaddr_in to={.sin_family=AF_INET,.sin_port=htons(137),.sin_addr={target}};
        if(sendto(fd,query,bytes,0,(void *)&to,sizeof(to))<0) { e=-errno; break; }
        struct pollfd w={fd,POLLIN,0};
        while(poll(&w,1,500)>0) {
            struct sockaddr_in from; socklen_t fl=sizeof(from);
            ssize_t k=recvfrom(fd,reply,sizeof(reply),0,(void *)&from,&fl);
            if(k<=0) break;
            if(tracing()) fprintf(stderr,"trace nbns %s from %s:%u flags %02x%02x answers %u bytes %zd\n",flood?"broadcast":"unicast",
                                  inet_ntoa(from.sin_addr),ntohs(from.sin_port),reply[2],reply[3],(unsigned)(reply[6]<<8|reply[7]),k);
            if(from.sin_port!=htons(137) || (!flood && from.sin_addr.s_addr!=target)) continue;
            if(cu_name_answer(reply,(size_t)k,query,bytes,address,0,0)) { close(fd); if(by_wins) *by_wins=!flood; return 0; }
        }
    }
    close(fd); return e;
}
int peer_open(void *ctx,const struct smb_path *path,struct smb_io *io,void **owner)
{
    (void)ctx; struct in_addr ip;
    if(!inet_aton(path->server,&ip)) {
        uint32_t a=0; int wins=0, e=peer_nbns(path->server,0x20,&a,&wins); if(e) return e;
        ip.s_addr=a; if(wins) peer_by_wins++; else peer_by_broadcast++;
    }
    const char *ports=env("PEER_PORTS","445,139"); int e=-ECONNREFUSED;
    for(const char *p=ports;*p;) {
        unsigned port=(unsigned)strtoul(p,0,10); while(*p && *p!=',') p++; if(*p) p++;
        int fd=socket(AF_INET,SOCK_STREAM,0); if(fd<0) return -errno;
        struct sockaddr_in to={.sin_family=AF_INET,.sin_port=htons((uint16_t)port),.sin_addr=ip};
        e=timeouts(fd); if(!e && connect(fd,(void *)&to,sizeof(to))) e=-errno;
        struct peer_tcp *t=calloc(1,sizeof(*t)); if(!t) { close(fd); return -ENOMEM; } t->fd=fd;
        if(!e && port==139) {
            uint8_t request[72]={0x81,0,0,68},response[4];
            encode_name(request+4,path->server,0x20); encode_name(request+38,"CIUKIOS",0);
            e=exact(t,request,sizeof(request),1); if(!e) e=exact(t,response,4,0);
            if(!e && (response[0]!=0x82 || response[1] || response[2] || response[3])) e=-ECONNREFUSED;
        }
        if(!e) { if(port==139) peer_sessions_139++; else peer_sessions_445++;
            *io=(struct smb_io){t,send_bytes,recv_bytes}; *owner=t; return 0; }
        close(fd); free(t);
    }
    return e;
}
void peer_close(void *ctx,void *owner) { (void)ctx; struct peer_tcp *t=owner; close(t->fd); free(t); }
int peer_random(void *ctx,void *out,size_t n)
{ (void)ctx; return getrandom(out,n,0)==(ssize_t)n ? 0 : -EIO; }

void peer_format(uint32_t a,char out[16]) { struct in_addr i={a}; inet_ntop(AF_INET,&i,out,16); }
