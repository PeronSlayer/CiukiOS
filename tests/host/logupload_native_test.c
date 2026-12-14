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
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/utsname.h>
#include <unistd.h>
static unsigned creates, frees, sockets, resolutions, route_calls;
static int no_route, cert_failure, connection_failure;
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
    struct ciuki_net_routes *r=out; r->size=bytes; r->version=1; r->count=1;
    r->routes[0]=(struct ciuki_net_route){.destination=no_route ? 0x0100007f : 0,.mask=no_route ? 0xff : 0,
        .gateway=1,.interface_address=2}; return 0;
}
int ciuki_resolve4_begin(const char *host,struct ciuki_resolve_query *q)
{ assert(!strcmp(host,"ciukios.com")); resolutions++; q->status=0;q->address=htonl(0x7f000001);return 0; }
int ciuki_resolve4_query(struct ciuki_resolve_query *q) { (void)q;assert(0);return -1; }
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
    assert(v->sin_port==htons(443) && v->sin_addr.s_addr==htonl(0x7f000001));
    if(connection_failure){errno=ECONNREFUSED;return -1;}return 0;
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
unsigned ciuki_tls_state(struct ciuki_tls *t) { assert(t);return BR_SSL_SENDAPP|(complete() ? BR_SSL_RECVAPP : 0); }
int ciuki_tls_engine_error(struct ciuki_tls *t) { assert(t);return 0; }
enum ciuki_tls_error ciuki_tls_pump(struct ciuki_tls *t,int fd,size_t *budget,bool *sent)
{ assert(t && fd==777 && budget && !sent);return CIUKI_TLS_OK; }
unsigned char *ciuki_tls_write(struct ciuki_tls *t,size_t *room) { assert(t);*room=sizeof(plaintext);return plaintext; }
void ciuki_tls_write_ack(struct ciuki_tls *t,size_t n)
{ assert(t && n<sizeof(request_bytes)-used);memcpy(request_bytes+used,plaintext,n);used+=n; }
void ciuki_tls_flush(struct ciuki_tls *t) { assert(t); }
const unsigned char *ciuki_tls_read(struct ciuki_tls *t,size_t *n)
{ assert(t && complete());*n=strlen(response)-received;return (const unsigned char *)response+received; }
void ciuki_tls_read_ack(struct ciuki_tls *t,size_t n) { assert(t);received+=n; }
static void reset(void)
{ creates=frees=sockets=resolutions=route_calls=0;no_route=cert_failure=connection_failure=0;used=received=0; }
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
    reset();hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_OK && !strcmp(r.code,"A1B2C3D4") && creates==1 && frees==1);
    assert(strstr((char *)request_bytes,"CiukiOS-test build-123") && !strstr((char *)request_bytes,"PRIVATE-MACHINE"));
    reset();hr_upload_memory("PKscrubbed",10,"Rescue description",&cancel,NULL,NULL,&r);
    assert(r.status==HR_UPLOAD_OK && strstr((char *)request_bytes,"Rescue description"));
    reset();cancel=1;hr_upload_file(argv[1],1,"optional",&cancel,&r);
    assert(r.status==HR_UPLOAD_CANCELED && !sockets);
    char data[20]={0};f=fopen(argv[1],"rb");assert(f && fread(data,1,sizeof(data),f)==15);assert(!memcmp(data,"PK\0ZIP-scrubbed",15));fclose(f);
    puts("PASS logupload native: saved file kept, consent, default route, DNS, fixed host/443, nonblocking socket, system trust/name verification arguments, certificate refusal retry, build identity without hostname, Rescue bytes");
    return 0;
}
