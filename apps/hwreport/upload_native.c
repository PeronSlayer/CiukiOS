/* SPDX-License-Identifier: MIT
 * Same nonblocking TLS engine, CA anchors and trust store as the browser.
 * No endpoint override exists in production. */
#include "upload.h"
#include "l10n.h"
#include "../../sdk/netsurf/port/tls.h"
#include <ciuki/net.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

struct transport { int fd; struct ciuki_tls *tls; };
static uint64_t now_ms(void *ctx)
{
    (void)ctx; struct timespec t={0}; clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000u+(uint64_t)t.tv_nsec/1000000u;
}
static int route_to(uint32_t address,int resolved)
{
    struct ciuki_net_routes r={0};
    if (ciuki_net_info(CIUKI_NET_INFO_ROUTES,&r,sizeof(r)) || r.version!=1 || r.size!=sizeof(r) || r.count>CIUKI_NET_ROUTES_MAX) return 0;
    /* A directly connected server needs no gateway (including the isolated
     * guestfwd fixture). Carrier alone, or a route to some other subnet, is
     * insufficient. Check again against the resolved fixed endpoint. */
    for (unsigned i=0;i<r.count;i++) {
        const struct ciuki_net_route *p=&r.routes[i];
        if (p->interface_address && (ntohl(p->interface_address)>>24)!=127 &&
            (!resolved || (address&p->mask)==p->destination)) return 1;
    }
    return 0;
}
static int online(void *ctx) { (void)ctx; return route_to(0,0); }
static void disconnect(void *ctx)
{
    struct transport *t=ctx; ciuki_tls_free(t->tls); t->tls=NULL;
    if (t->fd>=0) close(t->fd);
    t->fd=-1;
}
static int wait_socket(struct transport *t, short events, const struct hr_upload_wait *w)
{
    uint64_t before=now_ms(NULL);
    int e=hr_upload_check(w,before); if (e) return e;
    struct pollfd p={t->fd,events,0};
    int n=poll(&p,1,50);
    if (n<0 && errno!=EINTR) return -HR_UPLOAD_CONNECTION;
    if (n>0 && (p.revents&(POLLERR|POLLNVAL))) return -HR_UPLOAD_CONNECTION;
    /* POLLIN|POLLHUP can still hold the server's final response. Drain it;
     * a bare HUP (or a send-side HUP) cannot make further progress. */
    if (n>0 && (p.revents&POLLHUP) && !(events==POLLIN && (p.revents&POLLIN))) return -HR_UPLOAD_CONNECTION;
    /* Level readiness can remain set without TLS progress. Even then the
     * next turn must yield the CPU; poll alone need not block. */
    if (n!=0 || now_ms(NULL)==before) {
        struct timespec delay={.tv_nsec=10000000};
        if (nanosleep(&delay,NULL) && errno!=EINTR) return -HR_UPLOAD_CONNECTION;
    }
    e=hr_upload_check(w,now_ms(NULL));
    return e ? e : n>0 && (p.revents&events) ? 1 : 0;
}
static int tls_turn(struct transport *t, const struct hr_upload_wait *w)
{
    int e=hr_upload_check(w,now_ms(NULL)); if (e) return e;
    size_t budget=16384;
    enum ciuki_tls_error err=ciuki_tls_pump(t->tls,t->fd,&budget,NULL);
    if (err) return err==CIUKI_TLS_IO || err==CIUKI_TLS_EOF ? -HR_UPLOAD_CONNECTION : -HR_UPLOAD_TLS;
    unsigned state=ciuki_tls_state(t->tls);
    if (state&BR_SSL_CLOSED) return ciuki_tls_engine_error(t->tls) ? -HR_UPLOAD_TLS : -HR_UPLOAD_CONNECTION;
    if (budget==16384) {
        e=wait_socket(t,(short)((state&BR_SSL_SENDREC) ? POLLOUT : POLLIN),w);
        return e<0 ? e : 0;
    }
    return 0;
}
static int connect_tls(void *ctx, const struct hr_upload_wait *w)
{
    struct transport *t=ctx; struct ciuki_resolve_query q={0}; int e=0;
    struct hr_upload_wait dns=*w;
    uint64_t dns_end=now_ms(NULL)+5000u;
    if (dns.end_ms>dns_end) dns.end_ms=dns_end;
    if (ciuki_resolve4_begin("ciukios.com",&q)) return -HR_UPLOAD_CONNECTION;
    while (q.status==4) {
        e=hr_upload_check(&dns,now_ms(NULL)); if (e) break;
        struct timespec delay={.tv_nsec=10000000};
        if (nanosleep(&delay,NULL) && errno!=EINTR) { e=-HR_UPLOAD_CONNECTION; break; }
        e=hr_upload_check(&dns,now_ms(NULL)); if (e) break;
        q.action=CIUKI_RESOLVE_POLL;
        if (ciuki_resolve4_query(&q)) { e=-HR_UPLOAD_CONNECTION; break; }
    }
    if (e) { q.action=CIUKI_RESOLVE_CANCEL; (void)ciuki_resolve4_query(&q); return e; }
    if (q.status) return -HR_UPLOAD_CONNECTION;
    if (!route_to(q.address,1)) return -HR_UPLOAD_OFFLINE;
    e=hr_upload_check(w,now_ms(NULL)); if (e) return e;
    t->fd=socket(AF_INET,SOCK_STREAM,0);
    if (t->fd<0) return -HR_UPLOAD_CONNECTION;
    int flags=fcntl(t->fd,F_GETFL,0);
    if (flags<0 || fcntl(t->fd,F_SETFL,flags|O_NONBLOCK)<0) { disconnect(t); return -HR_UPLOAD_CONNECTION; }
    struct sockaddr_in peer={.sin_family=AF_INET,.sin_port=htons(443),.sin_addr={.s_addr=q.address}};
    if (connect(t->fd,(const struct sockaddr *)&peer,sizeof(peer))) {
        if (errno!=EINPROGRESS) e=-HR_UPLOAD_CONNECTION;
        else for (;;) {
            int n=wait_socket(t,POLLOUT,w);
            if (n<0) { e=n; break; }
            if (!n) continue;
            int error=0; socklen_t len=sizeof(error);
            if (getsockopt(t->fd,SOL_SOCKET,SO_ERROR,&error,&len) || error) e=-HR_UPLOAD_CONNECTION;
            break;
        }
    }
    if (!e) {
        enum ciuki_tls_error error=CIUKI_TLS_OK;
        t->tls=ciuki_tls_create_anonymous("ciukios.com",NULL,0,&error);
        if (!t->tls) e=-HR_UPLOAD_TLS;
        while (!e && !(ciuki_tls_state(t->tls)&BR_SSL_SENDAPP)) e=tls_turn(t,w);
    }
    if (e) disconnect(t);
    return e;
}
static long tls_send(void *ctx, const void *buf, size_t n, const struct hr_upload_wait *w)
{
    struct transport *t=ctx; size_t room=0; unsigned char *p;
    for (;;) {
        int e=hr_upload_check(w,now_ms(NULL)); if (e) return e;
        if (ciuki_tls_state(t->tls)&BR_SSL_RECVAPP) return 0; /* early 4xx */
        p=ciuki_tls_write(t->tls,&room); if (p && room) break;
        e=tls_turn(t,w); if (e) return e;
    }
    if (n>room) n=room;
    memcpy(p,buf,n); ciuki_tls_write_ack(t->tls,n); ciuki_tls_flush(t->tls);
    /* Flush before acknowledging consumption to the streaming caller. */
    while (ciuki_tls_state(t->tls)&BR_SSL_SENDREC) {
        if (ciuki_tls_state(t->tls)&BR_SSL_RECVAPP) return 0;
        int e=tls_turn(t,w); if (e) return e;
    }
    return (long)n;
}
static long tls_recv(void *ctx, void *buf, size_t cap, const struct hr_upload_wait *w)
{
    struct transport *t=ctx;
    for (;;) {
        int e=hr_upload_check(w,now_ms(NULL)); if (e) return e;
        size_t n=0; const unsigned char *p=ciuki_tls_read(t->tls,&n);
        if (p && n) { if (n>cap) n=cap; memcpy(buf,p,n); ciuki_tls_read_ack(t->tls,n); return (long)n; }
        if (ciuki_tls_state(t->tls)&BR_SSL_CLOSED) return ciuki_tls_engine_error(t->tls) ? -HR_UPLOAD_TLS : 0;
        e=tls_turn(t,w);
        /* A clean TLS close is EOF for close-delimited HTTP. */
        if (e==-HR_UPLOAD_CONNECTION && (ciuki_tls_state(t->tls)&BR_SSL_CLOSED) && !ciuki_tls_engine_error(t->tls)) return 0;
        if (e) return e;
    }
}
static void run(struct hr_upload_source source, int checked, const char *description, volatile int *cancel,
                void (*tick)(void *), void *ctx, struct hr_upload_result *result)
{
    struct transport t={.fd=-1};
    struct hr_upload_io io={&t,now_ms,online,connect_tls,tls_send,tls_recv,disconnect};
    char version[101]="";
    /* uname supplies CIUKI_VERSION and CIUKI_BUILD_ID from the running
     * kernel, including the Setup CD. Never transmit nodename. */
    struct utsname u;
    if (!uname(&u)) snprintf(version,sizeof(version),"%.64s %.34s",u.version,u.release);
    if (!version[0]) snprintf(version,sizeof(version),"%s", "CiukiOS (build identity unavailable)"); /* l10n-ignore: server build metadata */
    struct hr_upload_request r={.window_open=1,.checked=checked,.version=version,
        .lang=ciuki_intl_language()==CIUKI_LANG_IT ? "it" : "en",.description=description,
        .source=source,.wait={.cancel=cancel,.tick=tick,.ctx=ctx}};
    hr_upload(&r,&io,result);
}
static long file_read(void *ctx, size_t offset, void *out, size_t n)
{
    int fd=*(int *)ctx;
    if (lseek(fd,(off_t)offset,SEEK_SET)<0) return -1;
    ssize_t k; do { k=read(fd,out,n); } while (k<0 && errno==EINTR);
    return k;
}
void hr_upload_file(const char *path, int checked, const char *description, volatile int *cancel, struct hr_upload_result *result)
{
    *result=(struct hr_upload_result){.status=HR_UPLOAD_SKIPPED};
    if (!checked) return;
    int fd=open(path,O_RDONLY|O_CLOEXEC);
    struct stat s={0};
    if (fd<0) { result->status=HR_UPLOAD_FILE; return; }
    if (fstat(fd,&s) || !S_ISREG(s.st_mode) || s.st_size<0 || (uint64_t)s.st_size>HR_UPLOAD_MAX) {
        result->status=s.st_size>HR_UPLOAD_MAX ? HR_UPLOAD_TOO_BIG : HR_UPLOAD_FILE;
    } else run((struct hr_upload_source){&fd,(size_t)s.st_size,file_read},1,description,cancel,NULL,NULL,result);
    close(fd);
}
struct memory { const unsigned char *data; size_t bytes; };
static long memory_read(void *ctx, size_t offset, void *out, size_t n)
{
    struct memory *m=ctx; if (offset>m->bytes || n>m->bytes-offset) return -1;
    memcpy(out,m->data+offset,n); return (long)n;
}
void hr_upload_memory(const void *data, size_t bytes, const char *description, volatile int *cancel,
                      void (*tick)(void *), void *ctx, struct hr_upload_result *result)
{
    struct memory m={data,bytes};
    run((struct hr_upload_source){&m,bytes,memory_read},1,description,cancel,tick,ctx,result);
}
