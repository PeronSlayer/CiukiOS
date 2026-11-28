/* Authored HTTP/PAC peer over socketpairs: real browser transport without
 * sandbox-forbidden AF_INET sockets or a second copy of the HTTP parser.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <arpa/inet.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static int peers[4096];
static int managed[4096];
ssize_t __wrap_send(int fd,const void *p,size_t n,int flags)
{ struct iovec vector={(void *)p,n};struct msghdr message={.msg_iov=&vector,.msg_iovlen=1};return sendmsg(fd,&message,flags); }
ssize_t __wrap_recv(int fd,void *p,size_t n,int flags)
{ struct iovec vector={p,n};struct msghdr message={.msg_iov=&vector,.msg_iovlen=1};return recvmsg(fd,&message,flags); }
static void log_line(const char *line)
{ pthread_mutex_lock(&lock);const char *path=getenv("CIUKI_NETGAPS_WIRE");assert(path);FILE *f=fopen(path,"a");assert(f);fprintf(f,"%s\n",line);fclose(f);pthread_mutex_unlock(&lock); }
int __real_socket(int,int,int);
int __real_close(int);
int __wrap_socket(int domain,int type,int protocol)
{
    if(domain!=AF_INET)return __real_socket(domain,type,protocol);
    assert((type&15)==SOCK_STREAM && !protocol);int pair[2];if(socketpair(AF_UNIX,SOCK_STREAM,0,pair))return -1;
    assert(pair[0]<4096);pthread_mutex_lock(&lock);assert(!peers[pair[0]]);managed[pair[0]]=1;peers[pair[0]]=pair[1]+1;pthread_mutex_unlock(&lock);return pair[0];
}
int __wrap_close(int fd)
{
    pthread_mutex_lock(&lock);int peer=fd>=0 && fd<4096?peers[fd]:0;if(peer)peers[fd]=0;if(fd>=0 && fd<4096)managed[fd]=0;pthread_mutex_unlock(&lock);
    if(peer)__real_close(peer-1);return __real_close(fd);
}
int __real_getsockopt(int,int,int,void *,socklen_t *);
int __wrap_getsockopt(int fd,int level,int option,void *out,socklen_t *bytes)
{
    if(fd>=0 && fd<4096 && managed[fd] && level==SOL_SOCKET && option==SO_ERROR) {assert(*bytes>=sizeof(int));*(int *)out=0;*bytes=sizeof(int);return 0;}
    return __real_getsockopt(fd,level,option,out,bytes);
}
static int write_all(int fd,const char *p,size_t n)
{ while(n) {ssize_t wrote=send(fd,p,n,MSG_NOSIGNAL);if(wrote<0 && errno==EINTR)continue;if(wrote<=0)return -1;p+=wrote;n-=(size_t)wrote;}return 0; }
static void *serve(void *v)
{
    int fd=(int)(intptr_t)v;char request[32769];size_t used=0;
    while(used<sizeof(request)-1) {ssize_t n=recv(fd,request+used,sizeof(request)-1-used,0);if(n<0 && errno==EINTR)continue;if(n<=0)goto end;used+=(size_t)n;request[used]=0;if(strstr(request,"\r\n\r\n"))break;}
    log_line(request);
    const char *body,*kind;
    if(!strncmp(request,"GET /proxy.pac ",15)) {
        assert(!strstr(request,"Authorization:") && !strstr(request,"Cookie:"));
        body=getenv("CIUKI_NETGAPS_PAC");assert(body);kind="application/x-ns-proxy-autoconfig";
    } else {body="<html><body style='background:#124578;color:white'>Offline document</body></html>";kind="text/html";}
    char header[512];int n=snprintf(header,sizeof(header),"HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: public, max-age=0\r\nConnection: close\r\n\r\n",kind,strlen(body));
    if(!write_all(fd,header,(size_t)n)) (void)write_all(fd,body,strlen(body));
end:
    __real_close(fd);return NULL;
}
int __real_connect(int,const struct sockaddr *,socklen_t);
int __wrap_connect(int fd,const struct sockaddr *address,socklen_t length)
{
    if(address->sa_family!=AF_INET)return __real_connect(fd,address,length);
    assert(length>=sizeof(struct sockaddr_in));unsigned port=ntohs(((const struct sockaddr_in *)address)->sin_port);
    char line[64];snprintf(line,sizeof(line),"connect=%u",port);log_line(line);
    if(port==18081) {errno=ECONNREFUSED;return -1;}
    assert(port==18080 || port==18082);pthread_mutex_lock(&lock);int peer=peers[fd];peers[fd]=0;pthread_mutex_unlock(&lock);assert(peer);
    pthread_t thread;assert(!pthread_create(&thread,NULL,serve,(void *)(intptr_t)(peer-1)));pthread_detach(thread);return 0;
}
