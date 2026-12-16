/* SPDX-License-Identifier: MIT
 * Production file/route/DNS/socket adapter with a fake verified TLS engine.
 * The existing BearSSL tests separately exercise actual chain verification. */
#include "../../apps/hwreport/upload.h"
#include "../../sdk/netsurf/port/tls.h"
#include <ciuki/net.h>
#include <assert.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
static unsigned creates, frees, sockets, resolutions, route_calls;
static int no_route, cert_failure, connection_failure;
static int subnet, dns_failure, dns_pending, connecting, socket_error, hup, slow, immediate, buffered_hup, connect_stall;
static unsigned polls, sleeps, dns_polls, dns_cancels;
static uint64_t clock_ms;
static volatile int *cancel_at_sleep;
int __wrap_clock_gettime(clockid_t id,struct timespec *t)
{ assert(id==CLOCK_MONOTONIC); *t=(struct timespec){.tv_sec=(time_t)(clock_ms/1000),.tv_nsec=(long)(clock_ms%1000)*1000000}; return 0; }
int __wrap_nanosleep(const struct timespec *t,struct timespec *left)
{
    (void)left; assert(t->tv_sec==0 && t->tv_nsec==10000000);
    sleeps++; clock_ms+=10; if (cancel_at_sleep) *cancel_at_sleep=1; return 0;
}
int __wrap_poll(struct pollfd *p,nfds_t n,int ms)
{
    assert(n==1 && p->fd==777 && ms==50); assert(++polls<=12000);
    if (buffered_hup) { p->revents=POLLIN|POLLHUP;return 1; }
    if (hup) { p->revents=POLLHUP; return 1; }
    if (immediate || (connecting && !connect_stall)) { p->revents=p->events; return 1; }
    clock_ms+=(unsigned)ms; return 0;
}
int __wrap_getsockopt(int fd,int level,int option,void *out,socklen_t *bytes)
{
    assert(fd==777 && level==SOL_SOCKET && option==SO_ERROR && *bytes==sizeof(int));
    *(int *)out=socket_error; return 0;
}
static size_t used, received;
static unsigned char request_bytes[32768], plaintext[16384];
static const char response[]="HTTP/1.1 200 OK\r\nContent-Length: 12\r\n\r\nOK A1B2C3D4\n";
static int complete(void)
{
    char *end=strstr((char *)request_bytes,"\r\n\r\n"), *length=strstr((char *)request_bytes,"Content-Length:");
    size_t n=0;
    return end && length && sscanf(length,"Content-Length: %zu",&n)==1 && used==(size_t)(end+4-(char *)request_bytes)+n;
}
int ciuki_net_info(unsigned op,void *out,uint32_t bytes)
{
    route_calls++; assert(op==CIUKI_NET_INFO_ROUTES && bytes==sizeof(struct ciuki_net_routes));
    struct ciuki_net_routes *r=out; r->size=bytes; r->version=1; r->count=no_route ? 0 : 1;
    r->routes[0]=(struct ciuki_net_route){.destination=subnet ? htonl(subnet==1 ? 0x0a000200 : 0x0a000300) : 0,
        .mask=subnet ? htonl(0xffffff00) : 0,.gateway=subnet ? 0 : 1,.interface_address=htonl(0x0a00020f)}; return 0;
}
int ciuki_resolve4_begin(const char *host,struct ciuki_resolve_query *q)
{ assert(!strcmp(host,"ciukios.com")); resolutions++; q->status=dns_pending ? 4 : dns_failure ? 1 : 0;q->address=htonl(0x0a000264);return 0; }
int ciuki_resolve4_query(struct ciuki_resolve_query *q)
{
    assert(dns_pending);
    if (q->action==CIUKI_RESOLVE_CANCEL) dns_cancels++;
    else { assert(q->action==CIUKI_RESOLVE_POLL); dns_polls++; }
    return 0;
}
int __wrap_socket(int family,int type,int protocol)
{ assert(family==AF_INET && type==SOCK_STREAM && !protocol); sockets++;return 777; }
int __wrap_fcntl(int fd,int cmd,...)
{
    assert(fd==777); if(cmd==F_GETFL)return 0; assert(cmd==F_SETFL);
    va_list ap;va_start(ap,cmd);int flags=va_arg(ap,int);va_end(ap);assert(flags&O_NONBLOCK);return 0;
}
int __wrap_connect(int fd,const struct sockaddr *p,socklen_t bytes)
{
    assert(fd==777 && bytes==sizeof(struct sockaddr_in));const struct sockaddr_in *v=(const void *)p;
    assert(v->sin_port==htons(443) && v->sin_addr.s_addr==htonl(0x0a000264));
    if(connection_failure){errno=ECONNREFUSED;return -1;}
    if(connecting){errno=EINPROGRESS;return -1;}return 0;
}
int __real_close(int);
int __wrap_close(int fd) { return fd==777 ? 0 : __real_close(fd); }
int __wrap_uname(struct utsname *u)
{ memset(u,0,sizeof(*u));strcpy(u->version,"CiukiOS-test");strcpy(u->release,"build-123");strcpy(u->nodename,"PRIVATE-MACHINE");return 0; }
struct ciuki_tls *ciuki_tls_create(const char *host,const br_x509_trust_anchor *anchors,size_t count,enum ciuki_tls_error *error)
{
    (void)host; (void)anchors; (void)count; (void)error;
    assert(!"upload must never use the browser's personal client identity");
    return NULL;
}
struct ciuki_tls *ciuki_tls_create_anonymous(const char *host,const br_x509_trust_anchor *anchors,size_t count,enum ciuki_tls_error *error)
{
    creates++;assert(!strcmp(host,"ciukios.com") && !anchors && !count);
    *error=cert_failure ? CIUKI_TLS_CERT : CIUKI_TLS_OK;
    used=received=0;memset(request_bytes,0,sizeof(request_bytes));
    return cert_failure ? NULL : (struct ciuki_tls *)&creates;
}
void ciuki_tls_free(struct ciuki_tls *t) { if(t)frees++; }
unsigned ciuki_tls_state(struct ciuki_tls *t) { assert(t);return slow==1 ? BR_SSL_RECVREC : BR_SSL_SENDAPP|(complete() && !slow ? BR_SSL_RECVAPP : 0); }
int ciuki_tls_engine_error(struct ciuki_tls *t) { assert(t);return 0; }
enum ciuki_tls_error ciuki_tls_pump(struct ciuki_tls *t,int fd,size_t *budget,bool *sent)
{ assert(t && fd==777 && budget && !sent);if(buffered_hup && polls)slow=0;return CIUKI_TLS_OK; }
unsigned char *ciuki_tls_write(struct ciuki_tls *t,size_t *room) { assert(t);*room=sizeof(plaintext);return plaintext; }
void ciuki_tls_write_ack(struct ciuki_tls *t,size_t n)
{ assert(t && n<sizeof(request_bytes)-used);memcpy(request_bytes+used,plaintext,n);used+=n; }
void ciuki_tls_flush(struct ciuki_tls *t) { assert(t); }
const unsigned char *ciuki_tls_read(struct ciuki_tls *t,size_t *n)
{ assert(t && complete());*n=slow ? 0 : strlen(response)-received;return slow ? NULL : (const unsigned char *)response+received; }
void ciuki_tls_read_ack(struct ciuki_tls *t,size_t n) { assert(t);received+=n; }
static void reset(void)
{
    creates=frees=sockets=resolutions=route_calls=0;no_route=cert_failure=connection_failure=0;used=received=0;
    subnet=dns_failure=dns_pending=connecting=socket_error=hup=slow=immediate=0;
    buffered_hup=connect_stall=0;
    polls=sleeps=dns_polls=dns_cancels=0;clock_ms=0;cancel_at_sleep=NULL;
}
int main(int argc,char **argv)
{
    assert(argc==2);FILE *f=fopen(argv[1],"wb");assert(f);assert(fwrite("PK\0ZIP-scrubbed",1,15,f)==15);assert(!fclose(f));
    struct hr_upload_result r;volatile int cancel=0;
    reset();hr_upload_file(argv[1],0,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_SKIPPED && !sockets && !route_calls);
    reset();no_route=1;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_OFFLINE && !sockets && !creates);
    reset();cert_failure=1;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_TLS && r.attempts==2 && creates==2 && sockets==2 && !used);
    reset();connection_failure=1;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_CONNECTION && r.attempts==2 && sockets==2 && !creates);
    reset();dns_failure=1;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_CONNECTION && r.attempts==2 && resolutions==2 && !sockets);
    reset();dns_pending=1;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_TIMEOUT && r.attempts==1 && dns_cancels==1 && sleeps==500 && dns_polls==499 && !sockets);
    reset();dns_pending=1;cancel_at_sleep=&cancel;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_CANCELED && dns_cancels==1 && sleeps==1 && !dns_polls); cancel=0;
    reset();connecting=1;socket_error=ECONNREFUSED;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_CONNECTION && r.attempts==2 && polls==2 && sleeps==2 && !creates);
    reset();connecting=connect_stall=1;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_TIMEOUT && r.attempts==1 && polls==2400 && !creates);
    reset();connecting=1;cancel_at_sleep=&cancel;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_CANCELED && polls==1 && sleeps==1 && !creates);cancel=0;
    for (unsigned mode=0;mode<3;mode++) {
        reset();slow=mode==0 ? 1 : 2;immediate=mode==2;
        hr_upload_file(argv[1],1,"optional",&cancel,&r);
        assert(r.status==HR_UPLOAD_TIMEOUT && r.attempts==1 && creates==frees && clock_ms==HR_UPLOAD_MS);
        assert(polls==(immediate ? 12000u : 2400u) && sleeps==(immediate ? 12000u : 0u));
    }
    reset();slow=1;hup=1;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_CONNECTION && polls==2 && creates==frees);
    reset();slow=2;buffered_hup=1;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_OK && creates==frees && r.attempts==1);
    reset();slow=2;immediate=1;cancel_at_sleep=&cancel;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_CANCELED && sleeps==1 && creates==frees);cancel=0;
    reset();subnet=2;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_OFFLINE && !sockets && r.attempts==1);
    reset();subnet=1;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_OK && creates==frees);
    reset();hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_OK && !strcmp(r.code,"A1B2C3D4") && creates==1 && frees==1);
    assert(strstr((char *)request_bytes,"CiukiOS-test build-123") && !strstr((char *)request_bytes,"PRIVATE-MACHINE"));
    reset();hr_upload_memory("PKscrubbed",10,"Rescue description",&cancel,NULL,NULL,&r);
    assert(r.status==HR_UPLOAD_OK && strstr((char *)request_bytes,"Rescue description"));
    reset();cancel=1;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_CANCELED && !sockets);
    char data[20]={0};f=fopen(argv[1],"rb");assert(f && fread(data,1,sizeof(data),f)==15);assert(!memcmp(data,"PK\0ZIP-scrubbed",15));fclose(f);
    puts("PASS logupload native: saved file kept, consent, default/direct route, bounded DNS failure/cancel, refused/in-progress connect, slow handshake/response, ready-without-progress sleep, HUP/cancel, fixed host/443, system trust, Rescue bytes");
    return 0;
}
