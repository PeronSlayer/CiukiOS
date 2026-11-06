/* Native mail/news clients with fragmented protocol peers and real local I/O.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <sys/socket.h>
#include <poll.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <assert.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "../../../apps/terminal/terminal.h"
#include <ciuki/net.h>
#pragma clang diagnostic pop
static char response[8192],command[4096],output[8192],payload[8192];
static unsigned response_at,response_used,command_used,output_used,payload_used,closes,sends;
static int mode,in_data,refuse,broken,bad_reply,pending_polls,connect_error,short_write,disk_full,lost_ack,forward,bare_reply;
static uint64_t ms;
static void queue(const char *s) { size_t n=strlen(s);assert(response_used+n<sizeof(response));memcpy(response+response_used,s,n);response_used+=(unsigned)n; }
void term_write(struct terminal *t,const char *s)
{ (void)t;size_t n=strlen(s);assert(output_used+n<sizeof(output));memcpy(output+output_used,s,n+1);output_used+=(unsigned)n; }
int term_foreground_begin(struct terminal *t,enum term_foreground m) { t->foreground=m;return 0; }
void term_foreground_end(struct terminal *t) { t->foreground=0; }
int term_parse(char *s,char **args)
{ int n=0;for(char *p=strtok(s," \t");p;p=strtok(0," \t")) { assert(n<TERM_ARGS);args[n++]=p; }return n; }
int term_path(struct terminal *t,const char *name,char *out)
{ int n=snprintf(out,FM_PATH,"%s/%s",t->cwd,name);return n<0||n>=FM_PATH?-ENAMETOOLONG:0; }
int ciuki_resolve4_begin(const char *name,struct ciuki_resolve_query *q)
{ assert(!strcmp(name,"peer"));*q=(struct ciuki_resolve_query){.address=0x0200007f};return 0; }
int ciuki_resolve4_query(struct ciuki_resolve_query *q) { (void)q;assert(0);return -1; }
static int test_clock(clockid_t c,struct timespec *ts)
{ assert(c==CLOCK_MONOTONIC);ms++;*ts=(struct timespec){.tv_sec=(time_t)(ms/1000),.tv_nsec=(long)(ms%1000)*1000000};return 0; }
static int test_socket(int family,int type,int protocol)
{ assert(family==AF_INET&&type==SOCK_STREAM&&!protocol);return 100; }
static int test_connect(int fd,const struct sockaddr *sa,socklen_t n)
{ const struct sockaddr_in *p=(const void *)sa;assert(fd==100&&n==sizeof(*p));assert(ntohs(p->sin_port)==(mode==1?110:mode==2?25:119));errno=EINPROGRESS;return -1; }
static int test_fcntl(int fd,int op,...)
{ assert(fd==100&&(op==F_GETFL||op==F_SETFL));return 0; }
static int test_poll(struct pollfd *p,nfds_t n,int timeout)
{ assert(p->fd==100&&n==1&&timeout==10);if(pending_polls) { if(pending_polls>0)pending_polls--;return 0; }p->revents=p->events;return 1; }
static int test_option(int fd,int level,int name,void *p,socklen_t *n)
{ assert(fd==100&&level==SOL_SOCKET&&name==SO_ERROR&&*n==sizeof(int));*(int *)p=connect_error;return 0; }
static void completed_command(void)
{
    sends++;
    if(in_data) {
        if(!strcmp(command,".\r\n")) { in_data=0;if(!lost_ack)queue(refuse?"550 Rejected\r\n":mode==2?"250 Queued\r\n":"240 Posted\r\n"); }
        else { assert(payload_used+command_used<sizeof(payload));memcpy(payload+payload_used,command,command_used);payload_used+=command_used; }
    } else if(mode==1) {
        if(!strcmp(command,"USER owner\r\n"))queue("+OK User\r\n");
        else if(!strcmp(command,"PASS secret\r\n"))queue(refuse?"-ERR Denied\r\n":"+OK Accepted\r\n");
        else if(!strcmp(command,"RETR 1\r\n")||!strcmp(command,"TOP 1 2\r\n"))queue(broken?"+OK Message\r\npartial\r\n":"+OK Message\r\nSubject: Test\r\n\r\n..dot\r\nbody\r\n.\r\n");
        else if(!strcmp(command,"LIST\r\n"))queue("+OK List\r\n1 44\r\n.\r\n");
        else if(!strcmp(command,"UIDL\r\n"))queue("+OK IDs\r\n1 unique\r\n.\r\n");
        else if(!strcmp(command,"STAT\r\n"))queue("+OK 1 44\r\n");
        else if(!strcmp(command,"DELE 1\r\n")||!strcmp(command,"RSET\r\n")||!strcmp(command,"NOOP\r\n")||!strcmp(command,"QUIT\r\n"))queue("+OK Done\r\n");
        else assert(0);
    } else if(mode==2) {
        if(!strcmp(command,"EHLO ciukios\r\n"))queue(bad_reply?"250-Hello\r\n251 Wrong code\r\n":bare_reply?"250\r\n":"250-Hello\r\n250 PIPELINING\r\n");
        else if(!strcmp(command,"MAIL FROM:<owner@example.test>\r\n"))queue("250 Sender\r\n");
        else if(!strcmp(command,"RCPT TO:<reader@example.test>\r\n"))queue(forward?"251 Forwarding\r\n":"250 Recipient\r\n");
        else if(!strcmp(command,"DATA\r\n")) { queue("354 Go\r\n");in_data=1; }
        else if(!strcmp(command,"RSET\r\n"))queue("250 Reset\r\n");
        else if(!strcmp(command,"QUIT\r\n"))queue(bare_reply?"221\r\n":"221 Bye\r\n");
        else assert(0);
    } else {
        if(!strcmp(command,"GROUP ciuki.test\r\n"))queue("211 1 1 1 ciuki.test\r\n");
        else if(!strcmp(command,"LIST\r\n"))queue("215 List\r\nciuki.test 1 1 y\r\n.\r\n");
        else if(!strcmp(command,"ARTICLE 1\r\n"))queue(broken?"220 Article\r\npartial\r\n":"220 Article\r\nSubject: Test\r\n\r\n..dot\r\nbody\r\n.\r\n");
        else if(!strcmp(command,"AUTHINFO USER owner\r\n"))queue("381 Password\r\n");
        else if(!strcmp(command,"AUTHINFO PASS secret\r\n"))queue("281 Accepted\r\n");
        else if(!strcmp(command,"POST\r\n")) { queue("340 Go\r\n");in_data=1; }
        else if(!strcmp(command,"QUIT\r\n"))queue("205 Bye\r\n");
        else assert(0);
    }
    command_used=0;
}
static ssize_t test_send(int fd,const void *p,size_t n,int flags)
{
    assert(fd==100&&flags==MSG_NOSIGNAL&&n);if(n>2)n=2;
    for(size_t i=0;i<n;i++) { assert(command_used+1<sizeof(command));command[command_used++]=((const char *)p)[i];command[command_used]=0;
        if(command_used>=2&&command[command_used-2]=='\r'&&command[command_used-1]=='\n')completed_command(); }
    return (ssize_t)n;
}
static ssize_t test_recv(int fd,void *p,size_t n,int flags)
{ assert(fd==100&&!flags&&n);if(n>3)n=3;if(n>response_used-response_at)n=response_used-response_at;memcpy(p,response+response_at,n);response_at+=(unsigned)n;return (ssize_t)n; }
static int test_close(int fd) { if(fd<100)return close(fd);assert(fd==100);closes++;return 0; }
static ssize_t test_write(int fd,const void *p,size_t n)
{ assert(fd<100);if(disk_full) { errno=ENOSPC;return -1; }if(short_write&&n>1)n=1;return write(fd,p,n); }
#define clock_gettime test_clock
#define socket test_socket
#define connect test_connect
#define fcntl test_fcntl
#define poll test_poll
#define getsockopt test_option
#define send test_send
#define recv test_recv
#define close test_close
#define write test_write
#include "../../../apps/terminal/internet.c"
#undef close
#undef write
static void reset(int protocol)
{
    mode=protocol;response_at=response_used=command_used=output_used=payload_used=closes=sends=0;
    in_data=refuse=broken=bad_reply=pending_polls=connect_error=short_write=disk_full=lost_ack=forward=bare_reply=0;ms=0;output[0]=0;
    queue(mode==1?"+OK Ready\r\n":mode==2?"220 Ready\r\n":"200 Ready\r\n");
}
static int run(struct terminal *t,const char *script)
{ t->in_data=script;t->in_length=strlen(script);t->in_finite=1;char *args[]={mode==1?"POP3":mode==2?"SMTP":"NEWS","peer"};return term_internet_command(t,2,args); }
static void file(struct terminal *t,const char *name,const char *data)
{ char path[FM_PATH];assert(!term_path(t,name,path));FILE *f=fopen(path,"wb");assert(f);assert(fwrite(data,1,strlen(data),f)==strlen(data));assert(!fclose(f)); }
static void check_file(struct terminal *t,const char *name,const char *data)
{ char path[FM_PATH],buffer[1024];assert(!term_path(t,name,path));int fd=open(path,O_RDONLY);assert(fd>=0);ssize_t n=read(fd,buffer,sizeof(buffer));assert(n==(ssize_t)strlen(data)&&!memcmp(data,buffer,(size_t)n));assert(!close(fd)&&!unlink(path)); }
int main(int argc,char **argv)
{
    setvbuf(stdout,0,_IOLBF,0);assert(argc==2);struct terminal *t=calloc(1,sizeof(*t));assert(t);snprintf(t->cwd,sizeof(t->cwd),"%s",argv[1]);
    reset(1);short_write=1;assert(!run(t,"owner\nsecret\nstat\nlist\nuidl\nget 1 message.eml\ntop 1 2 headers.eml\ndelete 1\nreset\nnoop\nquit\n"));
    assert(closes==1&&!strstr(output,"secret")&&!t->input_secret);
    check_file(t,"message.eml","Subject: Test\r\n\r\n.dot\r\nbody\r\n");check_file(t,"headers.eml","Subject: Test\r\n\r\n.dot\r\nbody\r\n");
    reset(1);broken=1;assert(run(t,"owner\nsecret\nget 1 partial.eml\n")==-ECONNRESET&&closes==1);
    char path[FM_PATH];assert(!term_path(t,"partial.eml",path)&&access(path,F_OK)<0&&errno==ENOENT);
    reset(1);disk_full=1;assert(run(t,"owner\nsecret\nget 1 partial.eml\n")==-ENOSPC&&closes==1);
    assert(access(path,F_OK)<0&&errno==ENOENT);
    reset(1);refuse=1;assert(run(t,"owner\nsecret\n")==-EACCES&&closes==1&&!strstr(output,"secret"));
    reset(1);file(t,"existing.eml","keep");assert(run(t,"owner\nsecret\nget 1 existing.eml\n")==-EEXIST);check_file(t,"existing.eml","keep");
    reset(1);assert(run(t,"owner\nsecret\nget 0 bad.eml\n")==-EINVAL&&sends==2);
    reset(2);file(t,"outbox.eml","Subject: Test\n\n.dot\nbody");
    assert(!run(t,"from owner@example.test\nto reader@example.test\nsend outbox.eml\nquit\n"));
    assert(!in_data&&payload_used==strlen("Subject: Test\r\n\r\n..dot\r\nbody\r\n")&&!memcmp(payload,"Subject: Test\r\n\r\n..dot\r\nbody\r\n",payload_used));
    reset(2);refuse=1;assert(run(t,"from owner@example.test\nto reader@example.test\nsend outbox.eml\n")==-EACCES);assert(sends==9&&closes==1); /* no DATA replay */
    reset(2);lost_ack=1;assert(run(t,"from owner@example.test\nto reader@example.test\nsend outbox.eml\n")==-ECONNRESET&&sends==9&&closes==1);
    reset(2);forward=1;assert(!run(t,"from owner@example.test\nto reader@example.test\nsend outbox.eml\nquit\n"));
    reset(2);bad_reply=1;assert(run(t,"")==-EPROTO&&closes==1);
    reset(2);bare_reply=1;assert(!run(t,"quit\n")&&closes==1);
    reset(2);assert(run(t,"send outbox.eml\n")==-EINVAL&&sends==1);
    file(t,"eightbit.eml","Subject: Test\n\nbad\xc3\xa9\n");reset(2);
    assert(run(t,"from owner@example.test\nto reader@example.test\nsend eightbit.eml\n")==-EILSEQ&&closes==1);
    assert(!term_path(t,"eightbit.eml",path)&&!unlink(path));
    reset(3);assert(!run(t,"auth owner\nsecret\nlist\ngroup ciuki.test\narticle 1 article.eml\npost outbox.eml\nquit\n"));
    check_file(t,"article.eml","Subject: Test\r\n\r\n.dot\r\nbody\r\n");assert(!strstr(output,"secret")&&closes==1);
    reset(3);broken=1;assert(run(t,"article 1 partial.eml\n")==-ECONNRESET&&closes==1);assert(!term_path(t,"partial.eml",path)&&access(path,F_OK)<0);
    reset(3);pending_polls=4;assert(!run(t,"quit\n")&&ms>4);
    reset(3);connect_error=ECONNREFUSED;assert(run(t,"")==-ECONNREFUSED&&!sends&&closes==1);
    reset(3);pending_polls=-1;assert(run(t,"")==-ETIMEDOUT&&closes==1);
    reset(3);t->interrupted=1;assert(run(t,"")==-EINTR&&closes==1&&!t->input_secret);t->interrupted=0;
    assert(!term_path(t,"outbox.eml",path)&&!unlink(path));free(t);
    puts("PASS POP3/SMTP/NNTP: fragmented replies, authentication, message I/O, dot transparency, no overwrite/replay, malformed replies, delayed connect, timeout and cleanup");
}
