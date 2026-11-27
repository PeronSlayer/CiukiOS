/* Production transport/parser with a deterministic peer and monotonic clock.
 * No wall-clock sleeps, host networking, guest, or whole-response allocation.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_TEST_NET_SOURCE
#define CIUKI_TEST_NET_SOURCE "sdk/netsurf/port/net.c"
#endif
#include CIUKI_TEST_NET_SOURCE
#include <assert.h>

static uint64_t model_ms=1000;
static size_t received,wire_left;
static bool send_headers,stalled,slow_disk;
static unsigned callbacks;
static const char headers[]="HTTP/1.1 200 OK\r\nContent-Length: 33554432\r\nConnection: close\r\n\r\n";
static const char *response_headers=headers;

int __real_clock_gettime(clockid_t,struct timespec *);
int __wrap_clock_gettime(clockid_t id,struct timespec *t)
{
    if(id!=CLOCK_MONOTONIC)return __real_clock_gettime(id,t);
    t->tv_sec=(time_t)(model_ms/1000);t->tv_nsec=(long)(model_ms%1000)*1000000;
    return 0;
}
ssize_t __wrap_recv(int fd,void *buffer,size_t bytes,int flags)
{
    assert(fd==77);
    if(flags==(MSG_PEEK|MSG_DONTWAIT)){errno=EAGAIN;return -1;}
    assert(!flags);
    if(stalled){errno=EAGAIN;return -1;}
    model_ms+=100; /* A slow peer still delivers bytes regularly. */
    if(send_headers){
        size_t n=strlen(response_headers);
        assert(bytes>=n);memcpy(buffer,response_headers,n);
        send_headers=false;return (ssize_t)n;
    }
    assert(wire_left);
    if(bytes>wire_left)bytes=wire_left;
    memset(buffer,'C',bytes);wire_left-=bytes;return (ssize_t)bytes;
}
int __real_close(int);
int __wrap_close(int fd) { return fd==77?0:__real_close(fd); }
int __wrap_poll(struct pollfd *fds,nfds_t n,int timeout)
{ assert(n==1 && fds[0].fd==77 && timeout==0);fds[0].revents=0;return 0; }
static bool callback(void *ctx,enum ciuki_http_event event,const void *data,size_t bytes)
{
    (void)ctx;
    if(event==CIUKI_HTTP_DATA){
        const unsigned char *p=data;
        for(size_t i=0;i<bytes;i++)assert(p[i]=='C');
        received+=bytes;callbacks++;
        if(slow_disk && callbacks==1)model_ms+=31000;
    }
    return true;
}
static struct ciuki_job *job(struct ciuki_net *net)
{
    *net=(struct ciuki_net){0};
    for(unsigned i=0;i<CIUKI_NET_SLOTS;i++)net->connections[i].fd=-1;
    struct ciuki_request request={.host="fixture.example",.target="/download",.port=80};
    struct ciuki_job *j=ciuki_net_job(&request,callback,NULL);assert(j && admit(j));
    j->http->body_limit=CIUKI_HTTP_DOWNLOAD;
    j->started=true;j->started_ms=model_ms;j->owner=net;
    j->sent=j->request_bytes;j->transmitted=true;
    j->connection=&net->connections[0];
    net->connections[0]=(struct ciuki_connection){.fd=77,.state=TRANSFER,.job=j,
        .port=80,.origin_port=80,.host="fixture.example"};
    response_headers=headers;send_headers=true;wire_left=33554432;received=callbacks=0;stalled=slow_disk=false;
    return j;
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    struct ciuki_net net;
    struct ciuki_job *j=job(&net);
    while(!j->finished){
        ciuki_net_poll(&net);
        assert(!j->error);
    }
    assert(j->http->done && received==33554432 && !wire_left && callbacks>=2048);
    assert(model_ms-j->started_ms>30000);
    ciuki_net_job_free(j);
    puts("PASS 32 MiB production response: slow peer outlives 30 s, exact bounded-slice delivery");

    j=job(&net);slow_disk=true;
    ciuki_net_poll(&net);ciuki_net_poll(&net);ciuki_net_poll(&net);
    assert(!j->error && !j->finished && received==2*CIUKI_HTTP_SLICE);
    assert(ciuki_net_timeout(&net,-1)==30000);
    ciuki_net_cancel(j);ciuki_net_job_free(j);
    puts("PASS local disk callback exceeding 30 s does not expire the response");

    j=job(&net);ciuki_net_poll(&net);assert(!j->finished);
    stalled=true;model_ms+=29999;
    for(unsigned i=0;i<10;i++){ciuki_net_poll(&net);assert(!j->finished && ciuki_net_timeout(&net,-1)==1);}
    model_ms++;ciuki_net_poll(&net);
    assert(j->finished && j->error && j->io_errno==ETIMEDOUT && !j->http->done);
    ciuki_net_job_free(j);
    puts("PASS response inactivity: EAGAIN/poll turns cannot renew deadline; expires at exactly 30 s");

    j=job(&net);ciuki_net_poll(&net);ciuki_net_cancel(j);ciuki_net_poll(&net);
    assert(j->finished && j->cancelled && !j->http->done);ciuki_net_job_free(j);
    assert(!ciuki_net_pending_bytes());
    puts("PASS cancellation during progressing response releases parser/request state");

    j=job(&net);response_headers="HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n";
    ciuki_net_poll(&net);assert(j->finished && !j->error);
    ciuki_net_job_free(j);model_ms+=14000;
    struct ciuki_request request={.host="fixture.example",.target="/next",.port=80};
    j=ciuki_net_job(&request,callback,NULL);assert(j && ciuki_net_start(&net,j) && j->pooled);
    assert(ciuki_net_timeout(&net,-1)==30000);
    ciuki_net_cancel(j);ciuki_net_job_free(j);
    puts("PASS reused connection starts a fresh request deadline after previous response activity");
    return 0;
}
