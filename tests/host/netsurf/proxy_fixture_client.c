/* Production transport over a loopback HTTP CONNECT fixture.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <signal.h>
#include "sdk/netsurf/port/net.h"
#include "sdk/netsurf/port/proxy.h"
#include "proxy-anchors.h"
bool ciuki_host_clock_rtc(void) { return true; }
/* Only the OS endpoint is substituted. The production CONNECT parser and
 * BearSSL exchange real bytes with the independent Python proxy over a Unix
 * stream, which also works in a sandbox without AF_INET socket authority. */
int __wrap_socket(int domain,int type,int protocol)
{
    (void)type;assert(domain==AF_INET && !protocol);
    const char *fd=getenv("CIUKI_PROXY_FD");assert(fd);
    int result=dup(atoi(fd));assert(result>=0);return result;
}
int __wrap_connect(int fd,const struct sockaddr *address,socklen_t bytes)
{
    (void)fd;assert(bytes==sizeof(struct sockaddr_in));
    const struct sockaddr_in *a=(const void *)address;
    assert(a->sin_family==AF_INET && ntohs(a->sin_port)==3128);return 0;
}
int __wrap_getsockopt(int fd,int level,int option,void *value,socklen_t *bytes)
{
    (void)fd;assert(level==SOL_SOCKET && option==SO_ERROR && *bytes==sizeof(int));
    *(int *)value=0;return 0;
}
ssize_t __wrap_send(int fd,const void *data,size_t bytes,int flags)
{ assert(!(flags&~(MSG_DONTWAIT|MSG_NOSIGNAL)));return write(fd,data,bytes); }
ssize_t __wrap_recv(int fd,void *data,size_t bytes,int flags)
{ assert(!(flags&~MSG_DONTWAIT));return read(fd,data,bytes); }
static char data[16];static size_t received;
static bool receive(void *unused,enum ciuki_http_event event,const void *bytes,size_t count)
{
    (void)unused;
    if(event==CIUKI_HTTP_DATA) { assert(count<=sizeof(data)-received);memcpy(data+received,bytes,count);received+=count; }
    return true;
}
int main(int argc,char **argv)
{
    assert(argc==3);setvbuf(stdout,NULL,_IOLBF,0);signal(SIGPIPE,SIG_IGN);
    bool authenticate=!strcmp(argv[2],"authenticated");char auth[264];
    assert(!ciuki_proxy_basic(auth,sizeof(auth),"Aladdin","open sesame"));
    struct ciuki_request request={.host="fixture.example",.port=443,.tls=true,.target="/secure?fixture=1",
        .proxy_host="127.0.0.1",.proxy_port=(unsigned)atoi(argv[1]),.proxy_auth=authenticate?auth:NULL};
    struct ciuki_net *net=ciuki_net_create(ciuki_anchors,CIUKI_ANCHOR_COUNT);assert(net);
    struct ciuki_job *job=ciuki_net_job(&request,receive,NULL);assert(job && ciuki_net_start(net,job));
    for(unsigned i=0;i<10000 && !job->finished;i++) {
        ciuki_net_poll(net);struct timespec pause={.tv_nsec=1000000};nanosleep(&pause,NULL);
    }
    assert(job->finished);
    if(authenticate)assert(!job->error && !job->proxy_auth_required && received==5 && !memcmp(data,"Ciuki",5));
    else assert(job->error && job->proxy_auth_required && !received);
    ciuki_net_job_free(job);ciuki_net_destroy(net);assert(!ciuki_net_pending_bytes());
    printf("PASS host fixture proxy: %s, origin credential isolation, TLS verification and cleanup\n",argv[2]);return 0;
}
