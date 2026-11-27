/* Actual FTP/Telnet command implementation with byte-fragmenting TCP peers.
 * Only network syscalls and terminal input/output are substituted. Local files
 * use the host filesystem. SPDX-License-Identifier: MIT */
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
static char output[16384],control[4096],response[4096],sent_data[4096];
static unsigned output_used,control_used,response_at,response_used,data_at,data_used,sockets,closes,shut;
static const char *received_data="hello\r\nworld\r\0!";
static unsigned received_bytes=15;static int passive_fallback,malformed,timeout_poll,fail_transfer,telnet_mode;
static uint64_t ms;
void term_write(struct terminal *t,const char *s)
{ (void)t;size_t n=strlen(s);assert(output_used+n<sizeof(output));memcpy(output+output_used,s,n+1);output_used+=(unsigned)n; }
void term_printf(struct terminal *t,const char *fmt,...); /* unused */
int term_foreground_begin(struct terminal *t,enum term_foreground mode) { t->foreground=mode;return 0; }
void term_foreground_end(struct terminal *t) { t->foreground=0; }
int term_parse(char *text,char **args)
{ int n=0;for(char *p=strtok(text," \t");p;p=strtok(0," \t")) { assert(n<TERM_ARGS);args[n++]=p; }return n; }
int term_path(struct terminal *t,const char *s,char *p)
{ int n=snprintf(p,FM_PATH,"%s/%s",t->cwd,s);return n<0||n>=FM_PATH?-ENAMETOOLONG:0; }
int ciuki_resolve4_begin(const char *s,struct ciuki_resolve_query *q)
{ assert(!strcmp(s,"peer"));*q=(struct ciuki_resolve_query){.address=0x0200007f};return 0; }
int ciuki_resolve4_query(struct ciuki_resolve_query *q) { (void)q;assert(0);return -1; }
static void queue(const char *s)
{ size_t n=strlen(s);assert(response_used+n<sizeof(response));memcpy(response+response_used,s,n);response_used+=(unsigned)n; }
static int test_clock(clockid_t c,struct timespec *out)
{ assert(c==CLOCK_MONOTONIC);ms++;*out=(struct timespec){.tv_sec=(time_t)(ms/1000),.tv_nsec=(long)(ms%1000)*1000000};return 0; }
static int test_socket(int family,int type,int protocol)
{ assert(family==AF_INET&&type==SOCK_STREAM&&!protocol);return 100+(int)sockets++; }
static int test_connect(int fd,const struct sockaddr *p,socklen_t n)
{ assert(n==sizeof(struct sockaddr_in));const struct sockaddr_in *peer=(const void *)p;
  assert(peer->sin_addr.s_addr==0x0200007f);assert(ntohs(peer->sin_port)==(fd==100?(telnet_mode?23:21):1930));errno=EINPROGRESS;return -1; }
static int test_fcntl(int fd,int cmd,...)
{ assert(fd==100||fd==101);assert(cmd==F_GETFL||cmd==F_SETFL);return 0; }
static int test_poll(struct pollfd *p,nfds_t n,int timeout)
{ assert(n==1&&timeout==10);if(timeout_poll)return 0;p->revents=p->events;return 1; }
static int test_option(int fd,int level,int name,void *out,socklen_t *n)
{ assert(fd>=100&&level==SOL_SOCKET&&name==SO_ERROR&&*n==sizeof(int));*(int *)out=0;return 0; }
static ssize_t test_send(int fd,const void *p,size_t n,int flags)
{
    assert(flags==MSG_NOSIGNAL&&n);if(n>2)n=2;
    if(fd==101||telnet_mode) { assert(data_used+n<sizeof(sent_data));memcpy(sent_data+data_used,p,n);data_used+=(unsigned)n;return (ssize_t)n; }
    assert(fd==100&&control_used+n<sizeof(control));memcpy(control+control_used,p,n);control_used+=(unsigned)n;control[control_used]=0;
    if(control_used>=2&&!memcmp(control+control_used-2,"\r\n",2)) {
        if(!strncmp(control,"USER ",5))queue("331 Password\r\n");
        else if(!strncmp(control,"PASS ",5))queue("230 Logged on\r\n");
        else if(!strcmp(control,"EPSV\r\n"))queue(passive_fallback?"500 Unsupported\r\n":malformed?"229 (|||999999|)\r\n":"229 (|||1930|)\r\n");
        else if(!strcmp(control,"PASV\r\n"))queue("227 (203,0,113,99,7,138)\r\n");
        else if(!strncmp(control,"RETR ",5)||!strncmp(control,"STOR ",5)||!strncmp(control,"LIST",4)||!strncmp(control,"NLST",4))queue(fail_transfer?"550 Denied\r\n":"150 Opening\r\n226 Done\r\n");
        else if(!strncmp(control,"TYPE ",5))queue("200 Type set\r\n");
        else if(!strcmp(control,"QUIT\r\n"))queue("221 Bye\r\n");
        else assert(0);
        control_used=0;
    }return (ssize_t)n;
}
static ssize_t test_recv(int fd,void *p,size_t n,int flags)
{
    assert(!flags&&n);if(n>3)n=3;
    if(fd==101) { if(n>received_bytes-data_at)n=received_bytes-data_at;memcpy(p,received_data+data_at,n);data_at+=(unsigned)n;return (ssize_t)n; }
    assert(fd==100);if(n>response_used-response_at)n=response_used-response_at;memcpy(p,response+response_at,n);response_at+=(unsigned)n;return (ssize_t)n;
}
static int test_close(int fd) { if(fd<100)return close(fd);assert(fd==100||fd==101);closes++;return 0; }
static int test_shutdown(int fd,int how) { assert(fd==100&&how==SHUT_WR);shut++;return 0; }
#define clock_gettime test_clock
#define socket test_socket
#define connect test_connect
#define fcntl test_fcntl
#define poll test_poll
#define getsockopt test_option
#define send test_send
#define recv test_recv
#define close test_close
#define shutdown test_shutdown
#include "../../../apps/terminal/internet.c"
#undef close
static void reset(void)
{ memset(output,0,sizeof(output));output_used=control_used=response_at=response_used=data_at=data_used=sockets=closes=shut=0;
  passive_fallback=malformed=timeout_poll=fail_transfer=0;queue("220-Welcome\r\nintermediate text\r\n220 Ready\r\n"); }
static int run(struct terminal *t,const char *script)
{ t->in_data=script;t->in_length=strlen(script);t->in_finite=1;char *args[]={"FTP","peer"};return term_internet_command(t,2,args); }
static void check_file(struct terminal *t,const char *name,const void *expected,size_t n)
{ char path[FM_PATH],buffer[64]={0};assert(!term_path(t,name,path));int fd=open(path,O_RDONLY);assert(fd>=0&&read(fd,buffer,sizeof(buffer))==(ssize_t)n&&!memcmp(buffer,expected,n));assert(!close(fd));assert(!unlink(path)); }
int main(int argc,char **argv)
{
    setvbuf(stdout,0,_IOLBF,0);assert(argc==2);struct terminal *t=calloc(1,sizeof(*t));assert(t);snprintf(t->cwd,sizeof(t->cwd),"%s",argv[1]);
    reset();assert(!run(t,"owner\nsecret\nbinary\nget remote download\nquit\n"));
    assert(sockets==2&&closes==2&&!strstr(output,"secret"));check_file(t,"download",received_data,received_bytes);
    reset();passive_fallback=1;assert(!run(t,"owner\nsecret\nget remote download\nquit\n"));
    static const char text[]="hello\nworld\r!";check_file(t,"download",text,sizeof(text)-1);assert(sockets==2&&closes==2);
    reset();char path[FM_PATH];assert(!term_path(t,"upload",path));int fd=open(path,O_WRONLY|O_CREAT|O_EXCL,0600);static const char upload[]="a\nb\r\nc\rx\r";assert(fd>=0&&write(fd,upload,sizeof(upload)-1)==sizeof(upload)-1&&!close(fd));
    assert(!run(t,"owner\nsecret\nput upload remote\nquit\n"));static const char encoded[]="a\r\nb\r\nc\r\0x\r\0";assert(data_used==sizeof(encoded)-1&&!memcmp(sent_data,encoded,sizeof(encoded)-1));assert(!unlink(path));
    reset();malformed=1;assert(run(t,"owner\nsecret\nget remote download\n")==-EPROTO);assert(!term_path(t,"download",path));assert(access(path,F_OK)<0&&errno==ENOENT&&sockets==closes);
    reset();fail_transfer=1;assert(run(t,"owner\nsecret\nget remote download\n")==-EIO&&sockets==closes);assert(access(path,F_OK)<0);
    reset();timeout_poll=1;assert(run(t,"")==-ETIMEDOUT&&sockets==closes);
    reset();t->interrupted=1;assert(run(t,"")==-EINTR&&sockets==closes);t->interrupted=0;
    reset();struct ftp f={.t=t,.fd=100};assert(ftp_command(&f,"USER","x\r\nDELE file")==-EINVAL&&!control_used);
    /* All Telnet parser states survive single-byte reads. We only claim NVT
     * line mode and advertise DUMB, never an unimplemented VT100 emulator. */
    reset();response_at=response_used=0;struct telnet tel={0};
    unsigned char stream[]={255,251,1,255,251,1,255,253,24,255,250,24,1,255,240,'O','K','\r','\n',255,255};
    for(unsigned i=0;i<sizeof(stream);i++)assert(!telnet_byte(t,101,&tel,stream[i]));
    assert(tel.him[1]&&tel.us[24]&&data_used==16);assert(strstr(output,"OK\n"));
    assert(!memcmp(sent_data,"\xff\xfd\1\xff\xfb\30\xff\xfa\30\0DUMB\xff\xf0",16));
    assert(!telnet_byte(t,101,&tel,255)&&!telnet_byte(t,101,&tel,250));
    for(unsigned i=0;i<64;i++)assert(!telnet_byte(t,101,&tel,'x'));assert(telnet_byte(t,101,&tel,'x')==-EPROTO);
    reset();telnet_mode=1;response_at=response_used=0;queue("Remote login\r\n");
    t->in_data="hello\n";t->in_length=6;t->in_finite=1;
    char *telnet_args[]={"TELNET","peer"};assert(!term_internet_command(t,2,telnet_args));
    assert(data_used==7&&!memcmp(sent_data,"hello\r\n",7)&&shut==1&&closes==1&&strstr(output,"Remote login"));
    free(t);puts("PASS FTP: command dispatch/login/multiline replies, short TCP, EPSV/PASV peer confinement, binary/ASCII get+put, failures/cleanup, cancellation/deadlines; Telnet fragmented negotiation, duplicate offers, terminal type, IAC and bounds");return 0;
}
